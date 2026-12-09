#!/usr/bin/env python3
"""Independent, strict VT replay and coverage reconstruction for qualification.

This parser shares no production C++ code. It models pending right-margin wrap,
full-screen erasure, indexed/RGB SGR and explicit cursor movement. Unsupported
control sequences and non-single-cell Unicode fail closed. Logical coverage is
a reconstruction of the declared mask, not a Windows Terminal font screenshot.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import unicodedata
import xml.etree.ElementTree as ET

DEFAULT_FG = (0, 0, 0, 0)
DEFAULT_BG = (0, 0, 0, 0)
CSI = re.compile(r"\x1b\[([0-9;]*)([A-Za-z])")
BASE = [(0,0,0),(128,0,0),(0,128,0),(128,128,0),(0,0,128),(128,0,128),(0,128,128),(192,192,192),
        (128,128,128),(255,0,0),(0,255,0),(255,255,0),(0,0,255),(255,0,255),(0,255,255),(255,255,255)]
QUADRANTS = {0x20:0,0x2598:1,0x259D:2,0x2580:3,0x2596:4,0x258C:5,0x259E:6,0x259B:7,
             0x2597:8,0x259A:9,0x2590:10,0x259C:11,0x2584:12,0x2599:13,0x259F:14,0x2588:15}

def rgb(c):
    if c[0] == 0: raise ValueError("terminal default colour has no assumed RGB value")
    if c[0] == 2: return c[1:4]
    i=c[1]
    if i<16:return BASE[i]
    if i<232:
        v=i-16;levels=(0,95,135,175,215,255)
        return levels[v//36],levels[(v//6)%6],levels[v%6]
    return (8+10*(i-232),)*3

class Terminal:
    def __init__(self, columns, rows):
        if not 1<=columns<=1024 or not 1<=rows<=512: raise ValueError("unsafe terminal geometry")
        self.columns,self.rows=columns,rows
        self.x=self.y=0;self.pending=False;self.scrolls=0
        self.fg,self.bg=DEFAULT_FG,DEFAULT_BG
        self.cells=[(32,self.fg,self.bg)]*(columns*rows)

    def move(self,x,y):
        self.x=max(0,min(self.columns-1,x));self.y=max(0,min(self.rows-1,y));self.pending=False

    def replay(self, data):
        text=data.decode("utf-8","strict")
        pos=0
        while pos<len(text):
            ch=text[pos]
            if ch=="\x1b":
                m=CSI.match(text,pos)
                if not m:raise ValueError("unsupported or incomplete VT control")
                args=[int(v) if v else 0 for v in m[1].split(";")] if m[1] else []
                command=m[2];n=(args[0] if args else 1) or 1
                if command in ("H","f","G","C","D","A","B","E","F") and any(v>32767 for v in args):raise ValueError("cursor parameter out of range")
                if command in ("G","C","D","A","B","E","F") and len(args)>1:raise ValueError("extra cursor parameters")
                if command in ("H","f"):
                    if len(args)>2:raise ValueError("bad CUP")
                    self.move((args[1] or 1)-1 if len(args)>1 else 0,n-1)
                elif command=="G":self.move(n-1,self.y)
                elif command=="C":self.move(self.x+n,self.y)
                elif command=="D":self.move(self.x-n,self.y)
                elif command=="A":self.move(self.x,self.y-n)
                elif command=="B":self.move(self.x,self.y+n)
                elif command=="E":self.move(0,self.y+n)
                elif command=="F":self.move(0,self.y-n)
                elif command=="J":
                    if args!=[2]:raise ValueError("only full erasure admitted")
                    self.cells=[(32,self.fg,self.bg)]*(self.columns*self.rows)
                elif command=="m":
                    params=args or [0];i=0
                    while i<len(params):
                        p=params[i];i+=1
                        if p==0:self.fg,self.bg=DEFAULT_FG,DEFAULT_BG
                        elif p in (38,48):
                            if i>=len(params):raise ValueError("missing SGR color mode")
                            mode=params[i];i+=1
                            count=1 if mode==5 else 3 if mode==2 else 0
                            if not count or i+count>len(params):raise ValueError("bad SGR color")
                            values=params[i:i+count];i+=count
                            if any(not 0<=v<=255 for v in values):raise ValueError("invalid SGR component")
                            color=(1,values[0],0,0) if mode==5 else (2,*values)
                            if p==38:self.fg=color
                            else:self.bg=color
                        else:raise ValueError("unsupported SGR: "+str(p))
                else:raise ValueError("unsupported CSI: "+command)
                pos=m.end();continue
            cp=ord(ch)
            if unicodedata.category(ch) in ("Cc","Cf","Mn","Mc","Me","Cs") or unicodedata.east_asian_width(ch) in ("W","F"):
                raise ValueError("non-single-cell glyph")
            if self.pending:
                self.x=0;self.y+=1;self.pending=False
                if self.y==self.rows:
                    self.cells=self.cells[self.columns:]+[(32,self.fg,self.bg)]*self.columns
                    self.y=self.rows-1;self.scrolls+=1
            self.cells[self.y*self.columns+self.x]=(cp,self.fg,self.bg)
            if self.x==self.columns-1:self.pending=True
            else:self.x+=1
            pos+=1

def expected_cell(c):
    if len(c)==3 and isinstance(c[1],list):return (c[0],tuple(c[1]),tuple(c[2]))
    if len(c)!=9:raise ValueError("unsupported logical cell layout")
    fg=(1,c[7],0,0) if c[7]>=0 else (2,*c[1:4])
    bg=(1,c[8],0,0) if c[8]>=0 else (2,*c[4:7])
    return c[0],fg,bg

def assert_cells(t, logical, columns, rows):
    if not 1<=columns<=t.columns or not 1<=rows<=t.rows:raise ValueError("logical geometry exceeds physical screen")
    if len(logical)!=columns*rows:raise ValueError("cell count mismatch")
    for y in range(rows):
        for x in range(columns):
            if t.cells[y*t.columns+x]!=expected_cell(logical[y*columns+x]):
                raise ValueError(f"cell mismatch at {x},{y}")
    if t.scrolls:raise ValueError("stream caused terminal scrolling")

def assert_safe_end(t):
    if t.pending or t.x or t.y or t.fg!=DEFAULT_FG or t.bg!=DEFAULT_BG:
        raise ValueError("frame did not end at home with reset colour and cancelled wrap")

def digest_file(path):
    h=hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b""):h.update(chunk)
    return h.hexdigest()

def json_lines(path):
    with path.open(encoding="utf8") as stream:
        for line in stream:
            yield json.loads(line)

def live_v2_settings(record):
    generation=record.get("settings_generation")
    if type(generation) is not int or not 0<=generation<=0xffffffffffffffff:
        raise ValueError("live v2 settings_generation must be a nonnegative uint64")
    encoder=record.get("glyph_encoder")
    if (type(encoder) is not str or not 1<=len(encoder)<=64 or
            any(not 32<=ord(ch)<=126 for ch in encoder)):
        raise ValueError("live v2 glyph_encoder must be nonempty printable ASCII, at most 64 characters")
    quality=record.get("adaptive_quality")
    if type(quality) is not int or not 0<=quality<=2:
        raise ValueError("live v2 adaptive_quality must be an integer in 0..2")
    aspect=record.get("cell_aspect")
    if type(aspect) not in (int,float) or aspect<=0:
        raise ValueError("live v2 cell_aspect must be a finite positive number")
    try:
        finite_aspect=math.isfinite(aspect)
    except OverflowError:
        finite_aspect=False
    if not finite_aspect:
        raise ValueError("live v2 cell_aspect must be a finite positive number")
    fingerprint=record.get("atlas_fingerprint")
    if type(fingerprint) is not str or (fingerprint and
            re.fullmatch(r"[0-9a-fA-F]{16}",fingerprint) is None):
        raise ValueError("live v2 atlas_fingerprint must be empty or 16 hexadecimal characters")
    incremental=record.get("incremental")
    if type(incremental) is not bool:
        raise ValueError("live v2 incremental must be a boolean")
    return generation,(encoder,quality,aspect,fingerprint,incremental)

def verify_corpus(path):
    compact=reference=None;count=equalities=0;bytes_full=bytes_compact=bytes_reference=0
    header=None;footer=None
    last_source_generation=last_geometry_generation=None
    last_dimensions=None
    last_settings_generation=None;last_settings=None
    encountered_settings_generations=[];encoders=[]
    for record in json_lines(path):
        if header is None:
            if record.get("schema") not in ("asciiomium-vt-corpus-v1","asciiomium-live-vt-v1","asciiomium-live-vt-v2"):raise ValueError("corpus header schema")
            header=record
            continue
        if "complete_frames" in record:
            if footer is not None:raise ValueError("duplicate transcript footer")
            footer=record;continue
        if footer is not None:raise ValueError("record after transcript footer")
        if record.get("sequence")!=count:raise ValueError("noncontiguous corpus sequence")
        width,height=record["physical_columns"],record["physical_rows"]
        live=header["schema"] in ("asciiomium-live-vt-v1","asciiomium-live-vt-v2")
        live_v2=header["schema"]=="asciiomium-live-vt-v2"
        if live:
            source_generation=record.get("source_generation")
            geometry_generation=record.get("geometry_generation")
            for label,value,previous in (
                    ("source_generation",source_generation,last_source_generation),
                    ("geometry_generation",geometry_generation,last_geometry_generation)):
                if type(value) is not int or not 1<=value<=0xffffffffffffffff:
                    raise ValueError("live "+label+" must be a positive uint64")
                if previous is not None and value<previous:
                    raise ValueError("live "+label+" regressed")
            dimensions=tuple(record.get(key) for key in (
                "columns","rows","physical_columns","physical_rows"))
            if any(type(value) is not int or value<1 for value in dimensions):
                raise ValueError("live dimensions must be positive integers")
            force_full=record.get("force_full")
            if type(force_full) is not bool:
                raise ValueError("live force_full must be a boolean")
            changed_geometry=(last_geometry_generation is None or
                geometry_generation!=last_geometry_generation or dimensions!=last_dimensions)
            if changed_geometry and not force_full:
                raise ValueError("live initial frame or changed geometry requires full reconstruction")
            if live_v2:
                settings_generation,settings=live_v2_settings(record)
                if last_settings_generation is not None and settings_generation<last_settings_generation:
                    raise ValueError("live v2 settings_generation regressed")
                if settings_generation==last_settings_generation and settings!=last_settings:
                    raise ValueError("live v2 frame settings changed without a new settings generation")
                if settings_generation!=last_settings_generation and not force_full:
                    raise ValueError("live v2 initial or changed settings generation requires full reconstruction")
        if compact is None or (width,height)!=(compact.columns,compact.rows):
            compact=Terminal(width,height);reference=Terminal(width,height)
        corruption=bytes.fromhex(record.get("corruption_vt_hex",""))
        compact.replay(corruption);reference.replay(corruption)
        full_data=bytes.fromhex(record["full_vt_hex"])
        delta_data=bytes.fromhex(record.get("delta_vt_hex",record.get("selected_vt_hex","")))
        reference_data=bytes.fromhex(record.get("reference_delta_vt_hex",record.get("delta_vt_hex","")))
        oracle=Terminal(width,height);oracle.replay(full_data)
        compact.replay(delta_data);reference.replay(reference_data)
        assert_cells(oracle,record["cells"],record["columns"],record["rows"])
        assert_cells(compact,record["cells"],record["columns"],record["rows"])
        if "reference_delta_vt_hex" in record:
            assert_cells(reference,record["cells"],record["columns"],record["rows"])
            if reference.cells!=oracle.cells:raise ValueError("reference delta has stale cells outside viewport")
            equalities+=1
        if compact.cells!=oracle.cells:raise ValueError("compact delta has stale cells outside viewport")
        assert_safe_end(compact);assert_safe_end(oracle)
        if "reference_delta_vt_hex" in record:assert_safe_end(reference)
        if live:
            last_source_generation=source_generation
            last_geometry_generation=geometry_generation
            last_dimensions=dimensions
            if live_v2:
                if settings_generation!=last_settings_generation:
                    encountered_settings_generations.append(settings_generation)
                if settings[0] not in encoders:
                    encoders.append(settings[0])
                last_settings_generation=settings_generation
                last_settings=settings
        count+=1;equalities+=1
        bytes_full+=len(full_data);bytes_compact+=len(delta_data);bytes_reference+=len(reference_data)
    if not count:raise ValueError("empty VT corpus")
    if "frames" in header and header["frames"]!=count:raise ValueError("truncated or extended VT corpus")
    if header["schema"] in ("asciiomium-live-vt-v1","asciiomium-live-vt-v2"):
        if footer is None or footer.get("complete_frames")!=count:raise ValueError("incomplete live transcript")
    result=dict(frames=count,full_reference_equalities=equalities,full_bytes=bytes_full,
                selected_bytes=bytes_compact,reference_delta_bytes=bytes_reference)
    if header["schema"] in ("asciiomium-live-vt-v1","asciiomium-live-vt-v2"):
        result.update(last_source_generation=last_source_generation,
                      last_geometry_generation=last_geometry_generation)
    if header["schema"]=="asciiomium-live-vt-v2":
        result.update(last_settings_generation=last_settings_generation,
                      encountered_settings_generations=encountered_settings_generations,
                      encoders=encoders)
    return result

def coverage(cp, mode, masks):
    if cp in masks:return masks[cp]
    if mode=="halfblock-u2580" and cp==0x2580:return [255]*16+[0]*16
    if mode.startswith("quadrant") and cp in QUADRANTS:
        mask=QUADRANTS[cp];return [255 if mask&(1<<((y//4)*2+x//2)) else 0 for y in range(8) for x in range(4)]
    if mode.startswith("braille") and 0x2800<=cp<=0x28ff:
        bits=(1,8,2,16,4,32,64,128);v=cp-0x2800
        return [255 if v&bits[(y//2)*2+x//2] else 0 for y in range(8) for x in range(4)]
    if cp==32:return [0]*32
    raise ValueError("no declared coverage for glyph "+str(cp))

def raster_cells(data):
    columns,rows=data["columns"],data["rows"]
    masks={m[0]:m[1:] for m in data.get("masks",[])}
    if any(len(m)!=32 or any(not 0<=v<=255 for v in m) for m in masks.values()):raise ValueError("bad mask")
    result=bytearray(columns*4*rows*8*3)
    for i,c in enumerate(data["cells"]):
        cp,fg,bg=expected_cell(c);fg,bg=rgb(fg),rgb(bg)
        mask=coverage(cp,data["glyph_encoder"],masks);cx,cy=i%columns,i//columns
        for y in range(8):
            for x in range(4):
                a=mask[y*4+x];off=((cy*8+y)*columns*4+cx*4+x)*3
                for k in range(3):result[off+k]=(fg[k]*a+bg[k]*(255-a)+127)//255
    return bytes(result)

def verify_svg(path,pixels,width,height):
    root=ET.parse(path).getroot()
    if root.attrib.get("viewBox")!=f"0 0 {width} {height}":raise ValueError("SVG dimensions")
    output=bytearray(width*height*3)
    for node in root:
        tag=node.tag.rsplit("}",1)[-1]
        if tag in ("title","desc") and not list(node):continue
        if tag!="rect":raise ValueError("SVG contains unverified glyph or shape")
        fill=node.attrib.get("fill","black")
        color=(0,0,0) if fill=="black" else tuple(map(int,re.fullmatch(r"rgb\((\d+),(\d+),(\d+)\)",fill).groups()))
        x,y=int(node.attrib.get("x",0)),int(node.attrib.get("y",0))
        w=width if node.attrib.get("width")=="100%" else int(node.attrib["width"])
        h=height if node.attrib.get("height")=="100%" else int(node.attrib["height"])
        if x<0 or y<0 or w<=0 or h<=0 or x+w>width or y+h>height:raise ValueError("SVG rectangle outside viewport")
        for yy in range(y,y+h):
            for xx in range(x,x+w):output[(yy*width+xx)*3:(yy*width+xx)*3+3]=bytes(color)
    if output!=pixels:raise ValueError("independent SVG coverage differs from cell reconstruction")

def verify_snapshot(cells,vt,svg=None,ppm=None):
    data=json.loads(cells.read_text(encoding="utf8"))
    if data["schema"]!="asciiomium-cells-v1":raise ValueError("cells schema")
    t=Terminal(data["columns"],data["rows"]);t.replay(vt.read_bytes())
    assert_cells(t,data["cells"],data["columns"],data["rows"]);assert_safe_end(t)
    pixels=raster_cells(data);width,height=data["columns"]*4,data["rows"]*8
    if svg:verify_svg(svg,pixels,width,height)
    if ppm:ppm.write_bytes(f"P6\n{width} {height}\n255\n".encode()+pixels)
    return dict(cells=len(data["cells"]),coverage_pixels=width*height,
                raster_sha256=hashlib.sha256(pixels).hexdigest(),svg_verified=bool(svg))

def selftest():
    t=Terminal(2,1);t.replay(b"ab");assert not t.scrolls
    t.replay(b"\x1b[Hc");assert not t.scrolls
    unsafe=Terminal(2,1);unsafe.replay(b"abc");assert unsafe.scrolls==1
    t=Terminal(5,3);t.replay(b"\x1b[38;2;1;2;3;48;5;4mA\x1b[2CB\x1b[E\x1b[2GZ\x1b[H\x1b[0m")
    assert t.cells[0]==(65,(2,1,2,3),(1,4,0,0))
    assert t.cells[3][0]==66 and t.cells[6][0]==90
    for invalid in (b"\x1b[31m",b"\x1b[38;2;999;0;0m",b"\x1b[",b"\xff",b"\x1b[1;2C",b"\x1b[99999H","界".encode(),"x\u0301".encode(),"\u0903".encode()):
        try:Terminal(2,1).replay(invalid)
        except (ValueError,UnicodeError):pass
        else:raise AssertionError("negative VT accepted")
    stale=Terminal(2,1);stale.replay(b"ab\x1b[H")
    try:assert_cells(stale,[[99,[1,7,0,0],[1,0,0,0]],[98,[1,7,0,0],[1,0,0,0]]],2,1)
    except ValueError:pass
    else:raise AssertionError("missing changed cell accepted")
    explicit_defaults=[[32,[1,7,0,0],[1,0,0,0]]]
    try:assert_cells(Terminal(1,1),explicit_defaults,1,1)
    except ValueError:pass
    else:raise AssertionError("terminal default was confused with explicit palette colour")
    try:assert_cells(Terminal(1,1),explicit_defaults*2,2,1)
    except ValueError:pass
    else:raise AssertionError("logical geometry escaped physical bounds")
    for end in (b"a",b"\x1b[38;5;7m",b"\x1b[2G"):
        try:
            t=Terminal(3,1);t.replay(end);assert_safe_end(t)
        except ValueError:pass
        else:raise AssertionError("unsafe frame end accepted")
    return dict(negative_controls=True,delayed_wrap_control=True,default_colour_sentinel=True)

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("--corpus",type=Path)
    p.add_argument("--cells",type=Path);p.add_argument("--vt",type=Path);p.add_argument("--svg",type=Path)
    p.add_argument("--ppm",type=Path);p.add_argument("--report",type=Path);p.add_argument("--self-test",action="store_true")
    a=p.parse_args();result=dict(schema="asciiomium-independent-vt-v1",selftest=selftest())
    if a.corpus:result["corpus"]=verify_corpus(a.corpus)
    if a.cells:
        if not a.vt:p.error("--cells requires --vt")
        result["snapshot"]=verify_snapshot(a.cells,a.vt,a.svg,a.ppm)
    result["digests"]={str(x):digest_file(x) for x in (a.corpus,a.cells,a.vt,a.svg) if x}
    if a.report:a.report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf8")
    print(json.dumps(result,indent=2))
if __name__=="__main__":main()
