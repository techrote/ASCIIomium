#!/usr/bin/env python3
"""Frozen-source visual atlas and live CEF/VT qualification for Renaissance 003.

All captures are produced by real CEF from the staged, hash-checked local
fixture bundle. Native probe timings exclude CEF and VT; transcript runs include
deliberate oracle overhead and are never used as pipeline performance results.
"""
from __future__ import annotations
import argparse
from collections import defaultdict
import hashlib
import html
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import time
import zlib
from verify_vt_replay import digest_file, raster_cells, verify_corpus, verify_snapshot, verify_svg

PINNED_CEF = "151.3.17+gf059e67+chromium-151.0.7922.138"
FIXTURES = ("flat-ui", "render-lab", "colour-ramps", "raster-imagery", "motion-scroll", "creative-lab")
GRIDS = ((80,25), (120,40), (160,50))
VARIANTS = (
    ("halfblock", "halfblock", None), ("quadrant", "quadrant", None), ("braille", "braille", None),
    ("ui-fallback", "adaptive-ui", None), ("ui-consolas", "adaptive-ui", "Consolas"),
    ("detail-consolas", "adaptive-detail", "Consolas"), ("motion-consolas", "adaptive-motion", "Consolas"))
LIVE_CASES = (
    ("motion-halfblock", "motion-scroll", "halfblock", None, 80,25,0.5,False),
    ("motion-quadrant", "motion-scroll", "quadrant", None,120,40,0.5,False),
    ("motion-braille", "motion-scroll", "braille", None,160,50,0.5,False),
    ("ui-fallback", "render-lab", "adaptive-ui",None,80,25,0.5,True),
    ("ui-consolas", "render-lab", "adaptive-ui","Consolas",120,40,0.65,True),
    ("detail-consolas", "raster-imagery", "adaptive-detail","Consolas",160,50,0.5,True),
    ("motion-consolas", "motion-scroll", "adaptive-motion","Consolas",120,40,0.4,False),
    ("creative-detail", "creative-lab", "adaptive-detail","Consolas",80,25,0.5,False))

def require(condition, message):
    if not condition: raise ValueError(message)

def read_json(path):
    return json.loads(path.read_text(encoding="utf8"))

def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, sort_keys=True)+"\n",encoding="utf8")

def write_png(path, width, height, pixels):
    require(len(pixels)==width*height*3,"PNG pixel extent")
    def chunk(kind,data):
        return struct.pack(">I",len(data))+kind+data+struct.pack(">I",zlib.crc32(kind+data)&0xffffffff)
    rows=b"".join(b"\0"+pixels[y*width*3:(y+1)*width*3] for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",width,height,8,2,0,0,0))
                     +chunk(b"IDAT",zlib.compress(rows,6))+chunk(b"IEND",b""))

def bmp_rgb(path):
    data=path.read_bytes()
    require(data[:2]==b"BM" and len(data)>=54,"source BMP signature")
    offset=struct.unpack_from("<I",data,10)[0]
    width,height=struct.unpack_from("<ii",data,18)
    planes,bits=struct.unpack_from("<HH",data,26)
    compression=struct.unpack_from("<I",data,30)[0]
    require(width>0 and height!=0 and planes==1 and bits==32 and compression==0,"source BMP contract")
    h=abs(height);stride=width*4
    require(offset+stride*h<=len(data),"truncated source BMP")
    rgb=bytearray(width*h*3)
    for y in range(h):
        source_y=y if height<0 else h-1-y
        start=offset+source_y*stride
        for x in range(width):
            b,g,r,_=data[start+x*4:start+x*4+4]
            rgb[(y*width+x)*3:(y*width+x)*3+3]=bytes((r,g,b))
    return width,h,bytes(rgb)

class Campaign:
    def __init__(self, args):
        self.args=args;self.output=args.output.resolve();self.output.mkdir(parents=True,exist_ok=True)
        self.binary=args.binary.resolve();self.fixtures=self.binary/"fixtures"/"web"
        self.work=self.output/"unrelated-working-directory";self.work.mkdir(exist_ok=True)
        self.report={"schema":"asciiomium-renaissance-visual-v1","source_revision":args.expected_revision,
                     "success":False,"failure":None,"processes":[],"captures":[],"calibrations":[],
                     "native_cases":[],"live_cases":[],"physical_windows_terminal":False}
        self.identities=set();self.native_fingerprints={}
    def run(self, name, command, timeout=90):
        stdout=self.output/(name+".stdout.txt");stderr=self.output/(name+".stderr.txt")
        record={"name":name,"command":[str(v) for v in command],"timeout_seconds":timeout}
        self.report["processes"].append(record);started=time.perf_counter()
        try:
            with stdout.open("wb") as out,stderr.open("wb") as err:
                p=subprocess.run(record["command"],cwd=self.work,stdout=out,stderr=err,timeout=timeout)
            record.update(returncode=p.returncode,wall_seconds=time.perf_counter()-started)
            require(p.returncode==0,name+" exited "+str(p.returncode)+"; see retained stderr/stdout")
        except subprocess.TimeoutExpired:
            record.update(timed_out=True,wall_seconds=time.perf_counter()-started)
            raise
        finally:
            for label,path in (("stdout",stdout),("stderr",stderr)):
                if path.exists():record[label]={"file":path.name,"sha256":digest_file(path)}
    def live(self,name,fixture,mode,font,columns,rows,aspect=0.5,freeze=True,transcript=False,duration=1000):
        paths={k:self.output/(name+suffix) for k,suffix in
               (("report",".json"),("cells",".cells.json"),("vt",".vt"),("svg",".svg"),("transcript",".jsonl"))}
        command=[self.binary/"asciiomium_live.exe","--private","--fixture",fixture,"--width","960","--height","540",
                 "--columns",str(columns),"--rows",str(rows),"--cell-aspect",str(aspect),"--fit","contain",
                 "--glyph",mode,"--colors","1024","--filter","box","--fps","20","--cef-fps","60",
                 "--duration-ms",str(duration),"--no-terminal","--quiet","--report",paths["report"],
                 "--cells-output",paths["cells"],"--vt-output",paths["vt"],"--evidence-svg",paths["svg"],
                 "--pacing","deadline","--emitter","compact","--incremental","--verify-incremental"]
        if font:command+=["--atlas-font",font]
        if freeze:command+=["--freeze"]
        if transcript:command+=["--vt-transcript",paths["transcript"]]
        self.run(name,command)
        r=read_json(paths["report"]);identity=r["telemetry"]["identity"]
        require(identity["source_revision"]==self.args.expected_revision and identity["source_dirty"] is False,"live exact source")
        self.identities.add(identity["source_tree"])
        require(r["cef_compile"]==PINNED_CEF and r["cef_runtime"].startswith("151.3.17"),"pinned live CEF")
        require(r["load"]["complete"] and r["load"]["error_code"]==0,"live fixture load")
        require(r["runtime"]["closed_cleanly"] and r["runtime"]["terminal_restored"],"live CEF cleanup")
        require(r["browser"]["profile_cleanup"] and not r["callbacks"]["failed"],"live profile/callback cleanup")
        require(r["sandbox"]=="disabled-temporary-direct-executable-bootstrap","development security boundary")
        require(r["runtime"]["final_frame_matches_configuration"],"final frame/configuration authority")
        require(r["renderer"]["incremental_verified_frames"]==r["scheduler"]["rendered_frames"]>0,"every incremental frame independently full rendered")
        require(r["runtime"]["terminal_output"] is False,"headless result mislabelled")
        if font:
            require(r["renderer"]["atlas_model"]=="gdi-grayscale-selected-font-not-terminal-verified","measured font declaration")
            require(r["renderer"]["atlas_glyph_count"]>=20 and r["renderer"]["atlas_pixel_width"]>0,"empty measured atlas")
        elif mode.startswith("adaptive"):
            require(r["renderer"]["atlas_model"]=="font-unknown-ideal-structural-blocks","unknown font fallback declaration")
        for stage in ("source_acquisition","composition","sampling_and_fitting","complete_frame","selected_serialization"):
            t=r["telemetry"]["timing"][stage]
            require(t is not None and t["p99_ms"]>=0,"missing stage percentile "+stage)
        replay=verify_snapshot(paths["cells"],paths["vt"],paths["svg"])
        if transcript:
            replay["transcript"]=verify_corpus(paths["transcript"])
            require(replay["transcript"]["frames"]==r["scheduler"]["rendered_frames"]==r["runtime"]["vt_transcript_frames"],"transcript lost a rendered frame")
            require(r["runtime"]["diagnostic_transcript_overhead"],"oracle overhead was not disclosed")
        data=read_json(paths["cells"])
        pixels=raster_cells(data);png=self.output/(name+".png")
        write_png(png,columns*4,rows*8,pixels)
        entry={"name":name,"fixture":fixture,"mode":mode,"font":font,"columns":columns,"rows":rows,"cell_aspect":aspect,
               "report":paths["report"].name,"cells":paths["cells"].name,"preview":png.name,"replay":replay,
               "sha256":{key:digest_file(path) for key,path in paths.items() if path.exists()},
               "measurement_scope":"correctness with full-render and VT-oracle overhead; not throughput"}
        return entry,data,r
    def capture(self,fixture):
        name="source-"+fixture;image=self.output/(name+".bmp");report=self.output/(name+".json")
        url=(self.fixtures/(fixture+".html")).as_uri()+"?freeze=1"
        self.run(name,[self.binary/"asciiomium_cef_capture.exe","--url",url,"--width","960","--height","540",
                       "--min-paints","2","--min-rgb-span","32","--timeout-ms","20000","--output",image,"--report",report])
        r=read_json(report)
        require(r["schema"]=="asciiomium-cef-capture-v1" and r["cef_compile"]==PINNED_CEF,"capture identity")
        require(r["load"]["complete"] and r["load"]["error_code"]==0 and r["closed_cleanly"] and r["post_load_refresh"]["observed"],"real post-load CEF capture")
        width,height,pixels=bmp_rgb(image);require((width,height)==(960,540),"capture extent")
        png=self.output/(name+".png");write_png(png,width,height,pixels)
        self.report["captures"].append({"fixture":fixture,"source":image.name,"preview":png.name,
                                       "bmp_sha256":digest_file(image),"report_sha256":digest_file(report)})
        return image
    def native(self,fixture,image,label,mode,font,columns,rows,quality=1,aspect=0.5,samples=8,incremental=False):
        name="native-"+fixture+"-"+str(columns)+"x"+str(rows)+"-"+label+"-q"+str(quality)+"-a"+str(aspect).replace(".","_")+("-reuse" if incremental else "")
        report=self.output/(name+".json");cells=self.output/(name+".cells.json");svg=self.output/(name+".svg")
        command=[self.binary/"asciiomium_adaptive_probe.exe","--input",image,"--glyph",mode,"--columns",str(columns),
                 "--rows",str(rows),"--colors","1024","--filter","box","--fit","contain","--cell-aspect",str(aspect),
                 "--quality",str(quality),"--samples",str(samples),"--warmup","1","--report",report,"--cells",cells]
        svg_requested=columns==80 and rows==25 and fixture in ("flat-ui","render-lab","raster-imagery") and quality==1 and aspect==0.5 and not incremental
        if svg_requested:command+=["--evidence-svg",svg]
        if font:command+=["--atlas-tsv",self.output/("atlas-"+font.replace(" ","_")+".tsv")]
        if incremental:command+=["--incremental"]
        self.run(name,command,120)
        r=read_json(report);data=read_json(cells)
        require(r["source_revision"]==self.args.expected_revision and r["source_dirty"] is False,"native probe source identity")
        self.identities.add(r["source_tree"])
        require(r["final_full_reference_equal"] and r["samples"]==samples,"native full-reference parity")
        require(r["columns"]==columns and r["rows"]==rows and r["quality"]==quality,"native requested settings")
        require(r["colors"]=="1024" and r["filter"]=="box" and r["fit"]=="contain","native settings drift")
        timings=r["renderer_samples_ms"]
        require(len(timings)==samples and all(math.isfinite(t) and t>0 for t in timings),"native raw timing samples")
        require(abs(sum(timings)/samples-r["average_ms"])<1e-7*max(1,r["average_ms"]),"native timing arithmetic")
        require(min(timings)<=r["p50_ms"]<=r["p95_ms"]<=r["p99_ms"]<=max(timings),"native percentiles")
        fingerprint=self.native_fingerprints.setdefault(fixture,r["rgba_fnv1a64"])
        require(r["rgba_fnv1a64"]==fingerprint,"source pixels changed between native candidates")
        pixels=raster_cells(data)
        if svg_requested:verify_svg(svg,pixels,columns*4,rows*8)
        png=self.output/(name+".png");write_png(png,columns*4,rows*8,pixels)
        entry={"name":name,"fixture":fixture,"label":label,"mode":mode,"font":font,"columns":columns,"rows":rows,
               "quality":quality,"cell_aspect":aspect,"report":report.name,"cells":cells.name,"preview":png.name,
               "raster_sha256":hashlib.sha256(pixels).hexdigest(),"report_sha256":digest_file(report),
               "cells_sha256":digest_file(cells),"svg_verified":svg_requested,
               "average_ms":r["average_ms"],"p50_ms":r["p50_ms"],"p95_ms":r["p95_ms"],"p99_ms":r["p99_ms"],
               "process_cpu_ms":r["process_cpu_ms"],"families":r["final_glyph_families"],
               "scope":r["scope"],"sample_count":samples,"incremental":incremental}
        self.report["native_cases"].append(entry)
    def gallery(self):
        data=json.dumps({"captures":self.report["captures"],"cases":self.report["native_cases"]}).replace("</","<\\/")
        page="""<!doctype html><meta charset="utf-8"><title>ASCIIomium Renaissance visual atlas</title>
<style>body{margin:24px;background:#11151b;color:#e2e7ee;font:16px system-ui}select{font:inherit;margin:8px;padding:5px}
figure{margin:12px 0}img{image-rendering:pixelated;max-width:100%;background:black;border:1px solid #455}
.grid{display:grid;grid-template-columns:repeat(2,minmax(300px,1fr));gap:20px}small{color:#b4bfd0}pre{white-space:pre-wrap}
</style><h1>Real CEF pixels and terminal-cell reconstructions</h1>
<p>Every source is a controlled local Chromium/CEF capture. Terminal previews reconstruct the exported 4×8 masks independently.
GDI masks describe the selected installed font; physical Windows Terminal appearance remains unqualified.
Eight-sample timings are short renderer-only qualification windows; their p95/p99 are both the maximum.</p>
<label>Fixture <select id="fixture"></select></label><label>Grid <select id="grid"></select></label>
<label>Candidate <select id="mode"></select></label><div class="grid"><figure><figcaption>CEF source pixels</figcaption><img id="source"></figure>
<figure><figcaption id="candidateCaption"></figcaption><img id="candidate"><pre id="detail"></pre></figure>
<figure><figcaption>Legacy half-block, same captured pixels</figcaption><img id="reference"></figure></div>
<script>const data=DATA;const byId=id=>document.getElementById(id);
const add=(id,values)=>values.forEach(x=>byId(id).add(new Option(x,x)));
add('fixture',[...new Set(data.cases.map(x=>x.fixture))]);add('grid',['80x25','120x40','160x50']);
add('mode',[...new Set(data.cases.filter(x=>x.quality===1&&x.cell_aspect===0.5&&!x.incremental).map(x=>x.label))]);
function update(){let f=byId('fixture').value,g=byId('grid').value.split('x').map(Number),m=byId('mode').value;
let cases=data.cases.filter(x=>x.fixture===f&&x.columns===g[0]&&x.rows===g[1]&&x.quality===1&&x.cell_aspect===0.5&&!x.incremental);
let candidate=cases.find(x=>x.label===m),ref=cases.find(x=>x.label==='halfblock');
byId('source').src=data.captures.find(x=>x.fixture===f).preview;
byId('candidate').src=candidate.preview;byId('reference').src=ref.preview;
byId('candidate').style.width=byId('reference').style.width=(g[0]*8)+'px';
byId('candidateCaption').textContent=m+' — '+g.join('×')+' terminal cells';
byId('detail').textContent=JSON.stringify({p50_ms:candidate.p50_ms,p95_ms:candidate.p95_ms,p99_ms:candidate.p99_ms,families:candidate.families,report:candidate.report},null,2);}
['fixture','grid','mode'].forEach(id=>byId(id).onchange=update);byId('mode').value='ui-consolas';update();</script>"""
        (self.output/"visual-atlas.html").write_text(page.replace("DATA",data),encoding="utf8")
    def execute(self):
        require(os.name=="nt","real CEF campaign requires Windows")
        manifest=read_json(self.fixtures/"MANIFEST.json")
        for name,expected in manifest["files"].items():
            body=(self.fixtures/name).read_bytes()
            require(hashlib.sha1(b"blob "+str(len(body)).encode()+b"\0"+body).hexdigest()==expected,"fixture content drift: "+name)
        protocol={"schema":"asciiomium-renaissance-protocol-v1","fixtures":FIXTURES,"grids":GRIDS,"variants":VARIANTS,
                  "native_samples":8,"native_warmup":1,"source_viewport":[960,540],"sampling":"box","colors":"1024",
                  "live_cases":LIVE_CASES,"fixture_manifest_sha256":digest_file(self.fixtures/"MANIFEST.json"),
                  "selection":"fixed before any candidate measurements","physical_terminal":False,
                  "short_tail_limit":"with 8 samples nearest-rank p95 and p99 both equal maximum",
                  "timing_scopes":["frozen-source native renderer","live correctness with deliberate full/reference oracle overhead"]}
        write_json(self.output/"protocol.json",protocol)
        for font in ("Consolas","Courier New"):
            entry,data,_=self.live("calibration-"+font.replace(" ","_"),"render-lab","adaptive-ui",font,80,25,duration=700)
            atlas=self.output/("atlas-"+font.replace(" ","_")+".tsv")
            require(len(data["masks"])>=20,"missing actual installed-font masks")
            atlas.write_text("".join(" ".join(map(str,m))+"\n" for m in data["masks"]),encoding="ascii")
            entry.update(atlas=atlas.name,atlas_sha256=digest_file(atlas),mask_count=len(data["masks"]))
            self.report["calibrations"].append(entry)
        images={fixture:self.capture(fixture) for fixture in FIXTURES}
        for fixture,image in images.items():
            for columns,rows in GRIDS:
                for label,mode,font in VARIANTS:
                    self.native(fixture,image,label,mode,font,columns,rows)
        for quality in (0,1,2):
            for aspect in (0.4,0.65):
                for label,mode,font in VARIANTS[4:]:
                    self.native("render-lab",images["render-lab"],label,mode,font,80,25,quality,aspect)
        for mode in ("adaptive-ui","adaptive-detail","adaptive-motion"):
            self.native("render-lab",images["render-lab"],mode+"-courier",mode,"Courier New",120,40)
            self.native("render-lab",images["render-lab"],mode+"-reuse",mode,"Consolas",120,40,incremental=True)
        for name,fixture,mode,font,columns,rows,aspect,freeze in LIVE_CASES:
            entry,_,_=self.live("live-"+name,fixture,mode,font,columns,rows,aspect,freeze,True,1500)
            self.report["live_cases"].append(entry)
        require(len(self.identities)==1,"campaign mixed source trees")
        self.report["source_tree"]=next(iter(self.identities))
        self.report["protocol_sha256"]=digest_file(self.output/"protocol.json")
        self.report["native_full_reference_equalities"]=len(self.report["native_cases"])
        self.report["independent_live_frame_equalities"]=sum(c["replay"]["transcript"]["full_reference_equalities"] for c in self.report["live_cases"])
        self.report["success"]=True
        self.gallery()
    def finish(self):
        write_json(self.output/"summary.json",self.report)
        print(json.dumps({"success":self.report["success"],"source_revision":self.args.expected_revision,
                          "source_tree":self.report.get("source_tree"),"native_cases":len(self.report["native_cases"]),
                          "live_cases":len(self.report["live_cases"]),"summary_sha256":digest_file(self.output/"summary.json"),
                          "failure":self.report["failure"]},indent=2))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--binary",type=Path,required=True);p.add_argument("--output",type=Path,required=True)
    p.add_argument("--expected-revision",required=True)
    args=p.parse_args();campaign=Campaign(args)
    try:campaign.execute()
    except Exception as error:
        campaign.report["failure"]={"type":type(error).__name__,"message":str(error)}
        raise
    finally:campaign.finish()
if __name__=="__main__":main()
