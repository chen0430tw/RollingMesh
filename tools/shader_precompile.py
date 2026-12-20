"""DXC bytecode precompilation with an inverse batch budget and content-addressed cache.
Scheduling controls concurrent compiler jobs; it does not preempt a compiler or warm driver PSOs.
"""
import argparse,codecs,concurrent.futures,hashlib,json,math,os,re,struct,subprocess,tempfile,threading,time
from pathlib import Path

class ShaderError(RuntimeError):pass
class InverseBudget:
    def __init__(self,initial=6,minimum=1,decay=2.0):
        if not (1<=minimum<=initial<=32 and math.isfinite(decay) and decay>0):raise ValueError('budget requires 1 <= min <= initial <= 32 and decay > 0')
        self.initial,self.minimum,self.decay=initial,minimum,decay
    def value(self,round_index):
        if not math.isfinite(round_index) or round_index<0:raise ValueError('negative/nonfinite round')
        return self.minimum+(self.initial-self.minimum)/(1+round_index/self.decay)
    def jobs(self,round_index):return max(self.minimum,min(self.initial,math.floor(self.value(round_index)+1e-10)))

def digest(data):return hashlib.sha256(data).hexdigest()
def canonical(obj):return json.dumps(obj,sort_keys=True,separators=(',',':'),ensure_ascii=False).encode('utf-8')
def atomic_write(path,data):
    path=Path(path);path.parent.mkdir(parents=True,exist_ok=True)
    if path.is_file() and path.read_bytes()==data:return
    fd,tmp=tempfile.mkstemp(prefix='.rme-',dir=path.parent)
    try:
        with os.fdopen(fd,'wb') as f:f.write(data);f.flush();os.fsync(f.fileno())
        os.replace(tmp,path)
    finally:
        if os.path.exists(tmp):os.unlink(tmp)

def run(args):
    try:p=subprocess.run(list(map(str,args)),capture_output=True,timeout=120)
    except (OSError,subprocess.TimeoutExpired) as e:raise ShaderError(str(e)) from e
    if p.returncode:raise ShaderError(f'{Path(args[0]).name} exited {p.returncode}: '+p.stdout.decode('utf-8','replace')+p.stderr.decode('utf-8','replace'))
    return p.stdout.decode('utf-8','replace')+p.stderr.decode('utf-8','replace')

_identity={};_identity_lock=threading.Lock()
def compiler_identity(compiler):
    p=Path(compiler).resolve()
    files=[p]+[p.parent/name for name in ('dxcompiler.dll','dxil.dll') if (p.parent/name).is_file()]
    signature=tuple((str(f),f.stat().st_size,f.stat().st_mtime_ns,f.stat().st_ino)for f in files)
    with _identity_lock:
        old=_identity.get(p)
        if old is None or old[0]!=signature:
            old=(signature,[(str(f),digest(f.read_bytes()))for f in files]);_identity[p]=old
        return old[1]

def options(job):
    args=['-T',job['stage']+'_6_0','-E',job['entry']]
    flags=job.get('flags',[])
    if any(f.startswith(('-Zi','-Fd','-Qembed_debug','-Zss','-Zsb'))for f in flags):raise ShaderError('debug shader output is not supported by this release-bytecode cache')
    args+=flags
    for definition in job.get('defines',[]):args+=['-D',definition]
    for folder in job.get('include_dirs',[]):args+=['-I',str(Path(folder).resolve())]
    if job['backend']=='vk':args+=['-spirv','-fspv-target-env=vulkan1.3','-D','RME_VULKAN=1']+(['-fvk-invert-y']if job['stage']=='vs'else[])
    return args

_MAGIC=b'RMESC01\n'
def cache_read(path,key):
    try:
        if path.stat().st_size>64*1024*1024:return None
        data=path.read_bytes()
        if len(data)<12 or data[:8]!=_MAGIC or len(data)>64*1024*1024:return None
        n=struct.unpack('<I',data[8:12])[0]
        if n>16384 or 12+n>len(data):return None
        header=json.loads(data[12:12+n]);payload=data[12+n:]
        if header['key']!=key or digest(payload)!=header['sha'] or header['binary']<=0 or header['binary']>len(payload):return None
        split=header['binary'];return payload[:split],payload[split:]
    except (OSError,ValueError,KeyError,TypeError,struct.error):return None

def valid_bytecode(data,backend):return len(data)>=4 and (data[:4]==b'DXBC'if backend=='dx'else len(data)%4==0 and data[:4]==b'\x03\x02\x23\x07')

def compile_job(job,cache):
    start=time.perf_counter();cache=Path(cache);source=Path(job['source']).resolve();out=Path(job['output']);asm=Path(job['assembly'])if job.get('assembly')else None
    if job['backend'] not in ('vk','dx') or job['stage']not in ('vs','ps','cs'):raise ShaderError('unsupported shader backend/stage')
    compiler=Path(job['compiler']).resolve();opts=options(job)
    cache.mkdir(parents=True,exist_ok=True)
    # DXC preprocesses conditional/nested includes and built-in macros before hashing.
    with tempfile.TemporaryDirectory(prefix='work-',dir=cache)as temporary:
        work=Path(temporary);pre=work/'preprocessed.hlsl'
        run([compiler,*opts,'-P','-Fi',pre,source])
        text=pre.read_text(encoding='utf-8-sig')
        deps={str(source)}
        for match in re.finditer(r'^\s*#(?:line\s+|\s*)(?:\d+)\s+("(?:\\.|[^"\\])*")',text,re.M):
            try:
                dep=Path(codecs.escape_decode(match[1][1:-1].encode('utf-8'))[0].decode('utf-8'));dep=dep if dep.is_absolute()else source.parent/dep
                if dep.is_file():deps.add(str(dep.resolve()))
            except ValueError:pass
        # Keep original #line directives for diagnostics, but not as code identity.
        normalized=re.sub(r'^\s*#(?:line\s+|\s*)\d+[^\n]*$', '',text,flags=re.M)
        key=digest(canonical(dict(version=1,compiler=compiler_identity(compiler),options=opts,code=normalized,assembly=bool(asm))))
        location=cache/key[:2]/(key+'.rmesc');cached=cache_read(location,key)
        hit=cached is not None and valid_bytecode(cached[0],job['backend']) and (not asm or bool(cached[1]))
        if hit:binary,assembly=cached
        else:
            binary_path=work/'shader.bin';assembly_path=work/'shader.asm'
            # Compile the exact preprocessed snapshot: includes cannot change between hashing and codegen.
            args=[compiler,*opts,pre,'-Fo',binary_path]
            if asm:args+=['-Fc',assembly_path]
            run(args);binary=binary_path.read_bytes();assembly=assembly_path.read_bytes()if asm else b''
            if not valid_bytecode(binary,job['backend']):raise ShaderError('compiler returned invalid bytecode: '+str(source))
            payload=binary+assembly;header=canonical(dict(key=key,sha=digest(payload),binary=len(binary)))
            atomic_write(location,_MAGIC+struct.pack('<I',len(header))+header+payload)
        # No output is replaced until compilation succeeds. Failed jobs retain previous good outputs.
        atomic_write(out,binary)
        if asm:atomic_write(asm,assembly)
        return dict(name=job.get('name',out.name),key=key,cache_hit=hit,sha256=digest(binary),dependencies=sorted(deps),seconds=time.perf_counter()-start)

def precompile(jobs,cache,budget,report=None):
    outputs=[str(Path(j['output']).resolve())for j in jobs]
    if len(outputs)!=len(set(outputs)):raise ShaderError('duplicate shader output path')
    result={'curve':{'formula':'min+(initial-min)/(1+round/decay)','initial':budget.initial,'min':budget.minimum,'decay':budget.decay},'rounds':[],'jobs':[],'complete':False}
    start=time.perf_counter();index=0;round_index=0
    with concurrent.futures.ThreadPoolExecutor(max_workers=budget.initial)as pool:
        while index<len(jobs):
            count=min(budget.jobs(round_index),len(jobs)-index);batch=jobs[index:index+count]
            print(f'[shader-warmup] round={round_index} budget={budget.value(round_index):.3f} active={count} done={index}/{len(jobs)}',flush=True)
            futures=[pool.submit(compile_job,j,cache)for j in batch];failures=[];done=[]
            # Existing jobs finish even if a peer fails; no process cancellation or false success.
            for future in futures:
                try:done.append(future.result())
                except Exception as e:failures.append(str(e))
            result['jobs']+=done;result['rounds'].append(dict(round=round_index,budget=budget.value(round_index),jobs=count))
            if failures:
                result['errors']=failures
                if report:atomic_write(report,canonical(result)+b'\n')
                raise ShaderError('\n'.join(failures))
            index+=count;round_index+=1
    result.update(complete=True,seconds=time.perf_counter()-start,cache_hits=sum(j['cache_hit']for j in result['jobs']),compiled=sum(not j['cache_hit']for j in result['jobs']))
    if report:atomic_write(report,json.dumps(result,ensure_ascii=False,indent=2).encode('utf-8')+b'\n')
    print(f"[shader-warmup] complete={len(jobs)} cache_hits={result['cache_hits']} compiled={result['compiled']} seconds={result['seconds']:.3f}",flush=True)
    return result

def engine_jobs(source_dir,output_dir,dxc,vkdxc):
    jobs=[]
    for name in ('scene','fullscreen','tonemap','compute','live2d','blend','mmd','sparks','sparks_sim','preview','editor_overlay','spectrum','scene_lit','mmd_lit','spectrum_field','spectrum_volume','skin','scene_cull','scene_ao','scene_ao_blur','scene_ao_composite','scene_shadow','scene_shadow_lit','skin_depth','mmd_depth','mmd_hdr','avg','cel_hdr','cel_depth','stack','backdrop'):
        source='fullscreen'if name=='tonemap'else'avg'if name.startswith('cel_')else name
        stages=['cs']if name in ('compute','sparks_sim','spectrum_field','scene_cull')else ['vs','ps']
        for stage in stages:
            for backend,compiler in (('vk',vkdxc),('dx',dxc)):
                jobs.append(dict(name=f'{name}.{stage}.{backend}',source=str((Path(source_dir)/(source+'.hlsl')).resolve()),output=str((Path(output_dir)/f'{name}.{stage}.{backend}').resolve()),compiler=str(Path(compiler).resolve()),stage=stage,entry={'vs':'VSMain','ps':'PSMain','cs':'CSMain'}[stage],backend=backend,defines=['TONEMAP=1']if name=='tonemap'else['CEL_HDR=1']if name=='cel_hdr'else['CEL_DEPTH=1']if name=='cel_depth'else[]))
    return jobs

def write_depfile(path,output,deps):
    def escape(s):return str(s).replace('\\','/').replace('$','$$').replace('#','\\#').replace(' ','\\ ').replace(':','\\:')
    atomic_write(path,(escape(output)+': '+' '.join(escape(p)for p in sorted(set(deps)))+'\n').encode('utf-8'))

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--manifest',type=Path);p.add_argument('--emit-manifest',type=Path);p.add_argument('--source-dir',type=Path);p.add_argument('--output-dir',type=Path);p.add_argument('--dxc');p.add_argument('--vulkan-dxc');p.add_argument('--list-outputs',action='store_true');p.add_argument('--cache',type=Path,default=Path(__file__).resolve().parents[1]/'out/shader_cache');p.add_argument('--initial-jobs',type=int,default=6);p.add_argument('--min-jobs',type=int,default=1);p.add_argument('--decay-rounds',type=float,default=2);p.add_argument('--report',type=Path);p.add_argument('--depfile',type=Path);a=p.parse_args()
    try:
        if a.emit_manifest:
            if not all((a.source_dir,a.output_dir,a.dxc,a.vulkan_dxc)):raise ShaderError('manifest generation requires source/output directories and both compilers')
            jobs=engine_jobs(a.source_dir,a.output_dir,a.dxc,a.vulkan_dxc);atomic_write(a.emit_manifest,json.dumps({'version':1,'jobs':jobs},indent=2).encode('utf-8')+b'\n')
        elif a.manifest:jobs=json.loads(a.manifest.read_text(encoding='utf-8'))['jobs']
        else:raise ShaderError('provide --manifest or --emit-manifest')
        if a.list_outputs:
            print(';'.join(str(j['output'])for j in jobs));return 0
        if a.emit_manifest:return 0
        result=precompile(jobs,a.cache,InverseBudget(a.initial_jobs,a.min_jobs,a.decay_rounds),a.report)
        if a.depfile and jobs:write_depfile(a.depfile,jobs[0]['output'],[d for j in result['jobs']for d in j['dependencies']])
        return 0
    except (ShaderError,ValueError,KeyError,OSError)as e:print('[shader-warmup] error: '+str(e),file=__import__('sys').stderr);return 1
if __name__=='__main__':raise SystemExit(main())
