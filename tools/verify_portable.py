#!/usr/bin/env python3
"""Compile actual portable native tests. Does not qualify CEF or Win32.

Use --source for the exact predecessor and an external --output for build files.
Reports preserve commands, outputs, identities and failures in both configs.
"""
import argparse
import concurrent.futures
import hashlib
import json
import platform
from pathlib import Path
import subprocess
import time

SOURCES = ['geometry/viewport_transform','render/color_quantizer','render/glyph_atlas',
 'render/halfblock_renderer','render/ppm_loader','terminal/terminal_sequences',
 'terminal/full_frame_emitter','terminal/differential_frame_emitter','runtime/frame_scheduler',
 'runtime/timing_series','runtime/telemetry','runtime/process_metrics','browser/source_frame',
 'browser/popup_compositor','browser/browser_commands','browser/bounded_text','input/vt_input_parser',
 'benchmark/benchmark_result']
TESTS = ['render_golden','color_quantizer','full_frame_emitter','differential_frame_emitter',
 'live_runtime','runtime_telemetry','viewport_transform','source_frame','input_parser',
 'browser_commands','benchmark_result']

def run(command,cwd,timeout=180):
    start=time.monotonic()
    try:
        p=subprocess.run(command,cwd=cwd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=timeout)
        return dict(command=command,exit_code=p.returncode,seconds=time.monotonic()-start,output=p.stdout,passed=p.returncode==0)
    except subprocess.TimeoutExpired as e:
        out=e.stdout or b''
        if isinstance(out,bytes): out=out.decode('utf8','replace')
        return dict(command=command,exit_code=None,seconds=time.monotonic()-start,output=out,passed=False,timeout=True)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source',type=Path,default=Path(__file__).resolve().parents[1])
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--config',choices=['Debug','Release','both'],default='both')
    p.add_argument('--compiler',default='g++');p.add_argument('--jobs',type=int,default=2)
    a=p.parse_args(); root=a.source.resolve(); out=a.output.resolve();out.mkdir(parents=True,exist_ok=True)
    git=lambda *args:subprocess.check_output(['git','-C',str(root),*args],text=True).strip()
    sources=SOURCES+[s for s in ['render/adaptive_glyphs','app/render_settings'] if (root/'src'/f'{s}.cpp').is_file()]
    tests=TESTS+[t for t in ['adaptive_glyph','adaptive_glyphs','adaptive_renderer','render_settings'] if (root/'tests'/f'{t}_test.cpp').is_file()]
    report=dict(schema='asciiomium-portable-native-v1',source_revision=git('rev-parse','HEAD'),source_tree=git('rev-parse','HEAD^{tree}'),source_dirty=bool(git('status','--porcelain')),platform=platform.platform(),compiler=run([a.compiler,'--version'],root),scope='portable native logic only; no CEF/Win32/physical terminal',configurations=[])
    report['source_sha256']={s:hashlib.sha256((root/'src'/f'{s}.cpp').read_bytes()).hexdigest() for s in sources}
    for config in (['Debug','Release'] if a.config=='both' else [a.config]):
        directory=out/config;directory.mkdir(exist_ok=True)
        flags=['-std=c++20',*(['-O0','-g'] if config=='Debug' else ['-O3','-DNDEBUG']),'-Wall','-Wextra','-Werror','-pthread','-I'+str(root/'src'),'-I'+str(root/'tests'),'-DASCIIOMIUM_SOURCE_DIR="'+str(root)+'"']
        objects=[directory/(s.replace('/','_')+'.o') for s in sources]
        commands=[[a.compiler,*flags,'-c',str(root/'src'/f'{s}.cpp'),'-o',str(o)] for s,o in zip(sources,objects)]
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1,min(a.jobs,8))) as pool:
            compiled=list(pool.map(lambda c:run(c,root),commands))
        section=dict(name=config,compilation=compiled,tests=[]);report['configurations'].append(section)
        if all(c['passed'] for c in compiled):
            for name in tests:
                exe=directory/name
                linked=run([a.compiler,*flags,str(root/'tests'/f'{name}_test.cpp'),*map(str,objects),'-o',str(exe)],root)
                result=run([str(exe)],root,120) if linked['passed'] else dict(passed=False,output=linked['output'])
                section['tests'].append(dict(name=name,link=linked,run=result))
                print(config,name,'PASS' if result['passed'] else 'FAIL',flush=True)
                if not result['passed']:print(result['output'],flush=True)
        else:
            for c in compiled:
                if not c['passed']: print(c['output'],flush=True)
        dest=out/'report.json';dest.write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
    report['passed']=all(all(c['passed'] for c in s['compilation']) and len(s['tests'])==len(tests) and all(t['run']['passed'] for t in s['tests']) for s in report['configurations'])
    dest.write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
    print('report',dest,'sha256',hashlib.sha256(dest.read_bytes()).hexdigest(),flush=True)
    return 0 if report['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
