"""Compile the supported MME/SAS postprocess .fx subset to a two-backend RME package.
Unsupported script commands/states/semantics fail explicitly; no arbitrary code execution.
"""
import argparse, json, re, subprocess, sys, math
from pathlib import Path

class EffectError(ValueError): pass

def require(ok, message):
    if not ok: raise EffectError(message)

# Comments become spaces while quoted strings remain intact.
def uncomment(s):
    return re.sub(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*[\s\S]*?\*/', lambda m: m[0] if m[0].startswith('"') else ' '*len(m[0]), s)

def close(s, start, left, right):
    depth=0; quote=False; escape=False
    for i in range(start,len(s)):
        c=s[i]
        if quote:
            if escape: escape=False
            elif c=='\\': escape=True
            elif c=='"': quote=False
            continue
        if c=='"': quote=True
        elif c==left: depth+=1
        elif c==right:
            depth-=1
            if not depth:return i
    raise EffectError('Unclosed '+left)

def annotation(s, pos):
    while pos<len(s) and s[pos].isspace():pos+=1
    if pos<len(s) and s[pos]=='<':
        end=close(s,pos,'<','>'); return s[pos+1:end],end+1
    return '',pos

def attrs(s):
    result={}
    for match in re.finditer(r'\b(?:string|float[234]?|int|bool)\s+(\w+)\s*=\s*((?:"(?:\\.|[^"\\])*"\s*)+|[^;]+);',s):
        value=match[2].strip()
        result[match[1].lower()]=''.join(json.loads(x) for x in re.findall(r'"(?:\\.|[^"\\])*"',value)) if value.startswith('"') else value
    return result

def commands(text):
    for command in text.split(';'):
        if not command.strip():continue
        key,sep,value=command.partition('=')
        require(sep, 'Invalid script command: '+command)
        yield key.strip().lower(), value.strip()

def split_args(s):
    args=[];depth=0;start=0
    for i,c in enumerate(s):
        if c in '({[':depth+=1
        elif c in ')}]':depth-=1
        elif c==',' and depth==0:args.append(s[start:i].strip());start=i+1
    if s[start:].strip():args.append(s[start:].strip())
    return args

def numbers(s,count):
    value=s.strip()
    value=re.sub(r'^(?:float[234]?|int|bool)\s*\((.*)\)$',r'\1',value)
    value=value.strip('{}() ')
    result=[]
    for term in value.split(','):
        term=term.strip().removesuffix('f').removesuffix('F')
        if term in ('true','false'):result.append(float(term=='true'))
        elif term:result.append(float(term))
    if len(result)==1 and count>1:result*=count
    require(all(math.isfinite(x) for x in result),'Nonfinite literal parameter')
    require(len(result)==count,'Expected literal '+str(count)+' component initializer: '+s)
    return result+[0.]*(4-count)

class Compiler:
    def __init__(self,source):
        self.s=uncomment(source); self.textures=[];self.samplers=[];self.constants=[];self.techniques=[];self.pieces=[];self.functions={};self.structs={};self.matrices={};self.address=None;self.filter=None;self.mips=None
    def parse(self):
        s=self.s;pos=0;globalspec=None
        while pos<len(s):
            while pos<len(s) and s[pos].isspace():pos+=1
            if pos==len(s):break
            m=re.match(r'(technique|struct)\s+(\w+)',s[pos:])
            if m:
                kind,name=m.groups();start=pos;pos+=m.end();ann,pos=annotation(s,pos)
                while pos<len(s) and s[pos].isspace():pos+=1
                require(s[pos]=='{','Expected body for '+name)
                end=close(s,pos,'{','}');body=s[pos+1:end];pos=end+1
                if kind=='technique':self.techniques.append((name,attrs(ann),body))
                else:
                    fields=re.findall(r'(float[234]?)\s+(\w+)\s*:\s*(\w+)\s*;',body)
                    self.structs[name]=fields;self.pieces.append(s[start:pos]+';')
                while pos<len(s) and (s[pos].isspace() or s[pos]==';'):pos+=1
                continue
            m=re.match(r'(?:sampler2D|sampler)\s+(\w+)\s*=\s*sampler_state\s*\{',s[pos:],re.I)
            if m:
                start=pos+m.end()-1;end=close(s,start,'{','}');body=s[start+1:end];name=m[1]
                settings={k.lower():v.strip() for k,v in re.findall(r'(\w+)\s*=\s*([^;]+);',body)}
                require('texture' in settings,'Sampler has no texture: '+name)
                tex=settings.pop('texture').strip('<> ')
                for k,v in settings.items():
                    require(k in ('minfilter','magfilter','mipfilter','addressu','addressv','addressw'), 'Unsupported sampler state: '+k)
                    require((k.startswith('address') and v.upper() in ('CLAMP','WRAP')) or (k in ('minfilter','magfilter') and v.upper() in ('LINEAR','POINT')) or (k=='mipfilter' and v.upper() in ('NONE','LINEAR','POINT')), 'Only linear/clamp samplers currently supported: '+name)
                addr=settings.get('addressu','WRAP').upper()
                require(settings.get('addressv','WRAP').upper()==addr,'Mixed U/V addressing not implemented')
                require(self.address is None or self.address==addr,'Mixed sampler addressing not implemented')
                flt=settings.get('minfilter','POINT').upper();mips=settings.get('mipfilter','NONE').upper()
                require(flt==settings.get('magfilter','POINT').upper(),'Mixed min/mag filters not implemented')
                require(mips=='NONE' or mips==flt,'Independent mip filter mode not implemented')
                require(self.filter is None or (self.filter,self.mips)==(flt,mips),'Mixed sampler filter modes not implemented')
                self.filter=flt;self.mips=mips
                self.address=addr
                self.samplers.append((name,tex));pos=end+1
                if pos<len(s) and s[pos]==';':pos+=1
                continue
            # Texture and global declarations: annotation blocks may contain semicolons.
            m=re.match(r'((?:(?:static|const|uniform)\s+)*)(texture2D|texture|float4x4|float[234]?|int|bool)\s+(\w+)\s*(?::\s*(\w+))?\s*',s[pos:])
            if m:
                qual,typ,name,semantic=m.groups();cur=pos+m.end()
                if cur<len(s) and s[cur]=='(':
                    pass # function, handled below
                else:
                    ann,cur=annotation(s,cur);a=attrs(ann)
                    end=s.find(';',cur);require(end>=0,'Missing semicolon: '+name)
                    init=s[cur:end].strip();pos=end+1;semantic=(semantic or '').upper()
                    if typ.startswith('texture'):
                        require(semantic in ('RENDERCOLORTARGET','RENDERDEPTHSTENCILTARGET','MATERIALTEXTURE','TOONTEXTURE','SPHEREMAP'), 'Unsupported texture semantic '+semantic+' for '+name)
                        require(a.get('antialias','false').lower()=='false','Multisampled effect targets are not implemented')
                        ratio=numbers(a.get('viewportratio','1,1'),2)[:2]
                        fmt=a.get('format','A8R8G8B8').upper()
                        require(fmt in ('A8R8G8B8','X8R8G8B8','A16B16G16R16F','A32B32G32R32F','D24S8','D32F'), 'Unsupported target format '+fmt)
                        require(not any(k in a for k in ('dimensions','width','height','miplevels','resourcename')), 'Fixed dimensions/mips/external texture assets not implemented')
                        self.textures.append(dict(name=name,semantic=semantic,ratio=ratio,format=fmt));continue
                    if semantic=='STANDARDSGLOBAL':
                        require(globalspec is None,'Multiple STANDARDSGLOBAL declarations');globalspec=a
                        require(a.get('scriptorder') in ('postprocess','standard'),'Only postprocess and standard object effects supported')
                        require(a.get('scriptclass','scene') in ('scene','object'),'Unsupported ScriptClass')
                        require(a.get('scriptoutput','color')=='color','Only color output supported')
                        continue
                    if 'static' in qual or 'const' in qual:
                        require(not semantic,'Semantic on static global is unsupported: '+name)
                        require(init.startswith('='),'Static globals require an initializer: '+name)
                        # Macro permits computed per-frame values such as ViewportOffset=0.5/ViewportSize.
                        self.pieces.append('#define '+name+' ('+init[1:].strip().replace('{',typ+'(').replace('}',')')+')\n');continue
                    if typ=='float4x4':
                        require(a.get('object','Geometry').lower() in ('geometry','camera'),'Light matrices are not implemented')
                        require(semantic in ('WORLDVIEWPROJECTION','WORLD','WORLDINVERSETRANSPOSE'), 'Unsupported matrix semantic '+semantic)
                        require(len(self.constants)+4<=15,'Matrix exceeds fifteen float4 parameter slots')
                        self.matrices[name]=len(self.constants)
                        for row in range(4):self.constants.append(dict(name=name+'_'+str(row),semantic=semantic+'_'+str(row),count=4,default=[float(c==row) for c in range(4)]))
                        continue
                    require(semantic in ('','TIME','ELAPSEDTIME','VIEWPORTPIXELSIZE','DIFFUSE','AMBIENT','SPECULAR','SPECULARPOWER','POSITION','DIRECTION','MATERIALTEXTURE','SPHEREMAP','TOONTEXTURE'), 'Unsupported parameter semantic: '+semantic)
                    require(len(self.constants)<15,'At most fifteen float4 parameter slots supported')
                    count=int(typ[-1]) if typ[-1] in '234' else 1
                    default=numbers(init[1:],count) if init.startswith('=') else [0.]*4
                    if semantic in ('DIFFUSE','AMBIENT','SPECULAR','POSITION','DIRECTION'):
                        obj=a.get('object','Geometry').lower()
                        require(obj in ('geometry','light','camera'),'Unsupported semantic Object '+obj)
                        semantic+='_'+obj.upper()
                    self.constants.append(dict(name=name,semantic=semantic,count=count,default=default))
                    continue
            m=re.match(r'(\w+)\s+(\w+)\s*\(',s[pos:])
            require(m is not None,'Unsupported global syntax near: '+s[pos:pos+100])
            start=pos;ret,name=m.groups();argstart=pos+m.end()-1;argend=close(s,argstart,'(',')');cur=argend+1
            brace=s.find('{',cur);require(brace>=0,'Function has no body: '+name);end=close(s,brace,'{','}')
            args=split_args(s[argstart+1:argend]);require(name not in self.functions,'Overloaded shader helper functions not yet supported: '+name)
            self.functions[name]=(ret,args,s[cur:brace].strip())
            self.pieces.append(s[start:end+1]);pos=end+1
        require(globalspec is not None,'Missing STANDARDSGLOBAL postprocess declaration')
        require(self.techniques,'No technique')
        require(len([t for t in self.textures if t['semantic']=='RENDERCOLORTARGET'])<=8,'At most eight color textures supported')
        self.globalattrs=globalspec
        base={'','TIME','ELAPSEDTIME','VIEWPORTPIXELSIZE'}
        object_parameters={'DIFFUSE_GEOMETRY','AMBIENT_GEOMETRY','SPECULAR_GEOMETRY','SPECULARPOWER','DIRECTION_LIGHT','DIFFUSE_LIGHT','AMBIENT_LIGHT','SPECULAR_LIGHT','POSITION_CAMERA','MATERIALTEXTURE','SPHEREMAP','TOONTEXTURE'}
        object_parameters.update(prefix+'_'+str(row) for prefix in ('WORLDVIEWPROJECTION','WORLD','WORLDINVERSETRANSPOSE') for row in range(4))
        for p in self.constants:
            require(p['semantic'] in (base-{'ELAPSEDTIME','VIEWPORTPIXELSIZE'}|object_parameters if globalspec['scriptorder']=='standard' else base),'Unsupported semantic for this effect kind: '+p['semantic'])
        for t in self.textures:
            require(t['semantic'] in (('MATERIALTEXTURE','TOONTEXTURE','SPHEREMAP') if globalspec['scriptorder']=='standard' else ('RENDERCOLORTARGET','RENDERDEPTHSTENCILTARGET')),'Texture semantic does not match effect kind')
            require(all(0<x<=4 for x in t['ratio']),'Target ratio outside (0,4]')
        return self

    def wrapper(self,vs,ps):
        object_mode=self.globalattrs.get('scriptorder')=='standard'
        fields={'POSITION':('position','float4'),'POSITION0':('position','float4'),'TEXCOORD':('uv','float4'),'TEXCOORD0':('uv','float4'),'TEXCOORD1':('tc1','float4'),'TEXCOORD2':('tc2','float4'),'NORMAL':('normal','float4'),'NORMAL0':('normal','float4'),'COLOR':('color','float4'),'COLOR0':('color','float4'),'VPOS':('position','float4')}
        output='struct RMEOutput { float4 position:SV_Position; float4 uv:TEXCOORD0; float4 tc1:TEXCOORD1; float4 tc2:TEXCOORD2; float4 normal:TEXCOORD6; float4 color:COLOR0; };\n'
        def field(sem):
            require(sem.upper() in fields,'Unsupported shader IO semantic '+sem)
            return fields[sem.upper()][0]
        def value(typ,sem,isvs):
            name=field(sem)
            val=({'position':'p','uv':'uv','normal':'n','color':'float4(1,1,1,1)'}.get(name,'float4(0,0,0,0)')) if isvs else 'v.'+name
            return val+('' if typ=='float4' else '.xyz' if typ=='float3' else '.xy' if typ=='float2' else '.x')
        def pack(typ,var):
            require(typ in ('float','float2','float3','float4'),'Unsupported output type '+typ)
            return var if typ=='float4' else 'float4('+var+(',0,1)' if typ=='float2' else ',1)' if typ=='float3' else ',0,0,1)')
        def call(fn,isvs):
            require(fn in self.functions,'Unknown shader entry '+fn)
            ret,args,sem=self.functions[fn];decl=[];actual=[];assign=[]
            for i,arg in enumerate(args):
                m=re.fullmatch(r'(?:(in|out|inout|uniform)\s+)?(\w+)\s+(\w+)(?:\s*:\s*(\w+))?',arg.strip())
                require(m is not None,'Unsupported shader argument: '+arg)
                direction,typ,name,semantic=m.groups();var='a'+str(i)
                require(direction!='uniform','Uniform entry arguments not yet supported')
                if typ in self.structs:
                    require(direction not in ('out','inout'),'Out struct parameters are unsupported')
                    decl.append(typ+' '+var+';')
                    for ft,key,fs in self.structs[typ]:decl.append(var+'.'+key+'='+value(ft,fs,isvs)+';')
                else:
                    require(semantic,'Missing entry IO semantic: '+arg)
                    decl.append(typ+' '+var+(';' if direction=='out' else '='+value(typ,semantic,isvs)+';'))
                actual.append(var)
                if isvs and direction in ('out','inout'):assign.append('o.'+field(semantic)+'='+pack(typ,var)+';')
            invoke=fn+'('+','.join(actual)+')'
            if isvs:
                decl.append('RMEOutput o=(RMEOutput)0; o.position=p; o.uv=uv; o.normal=n; o.color=1;')
                if ret=='void':decl.append(invoke+';')
                elif ret in self.structs:
                    decl.append(ret+' result='+invoke+';')
                    for ft,key,fs in self.structs[ret]:assign.append('o.'+field(fs)+'='+pack(ft,'result.'+key)+';')
                else:raise EffectError('VS must return struct or use out parameters')
                return ''.join(decl+assign)+'return o;'
            require(ret=='float4','PS must return float4')
            return ''.join(decl)+'return '+invoke+';'
        if object_mode:
            output+='struct RMEInput{float3 p:POSITION;float3 n:NORMAL;float2 uv:TEXCOORD0;};\nRMEOutput VSMain(RMEInput v){float4 p=float4(v.p,1),n=float4(-v.n,0),uv=float4(v.uv,0,1);'+call(vs,True)+'}\n'
        else:
            output+='RMEOutput VSMain(uint id:SV_VertexID){float4 uv=float4(float2((id<<1)&2,id&2),0,1),n=float4(0,0,1,0);float4 p=float4(uv.xy*float2(2,-2)+float2(-1,1),0,1);'+call(vs,True)+'}\n'
        output+='float4 PSMain(RMEOutput v):SV_Target{'+call(ps,False)+'}\n'
        return output

    def plan(self, technique=None):
        wanted=technique
        if not wanted and 'script' in self.globalattrs:
            cmd=list(commands(self.globalattrs['script']));require(len(cmd)==1 and cmd[0][0]=='technique','Unsupported global Script');wanted=cmd[0][1]
        selected=[t for t in self.techniques if not wanted or t[0]==wanted]
        if not wanted and len(selected)>1 and self.globalattrs.get('scriptorder')=='standard':selected=[t for t in selected if t[1].get('mmdpass','').lower()=='object']
        require(len(selected)==1,'Select one technique explicitly with --technique')
        name,ann,body=selected[0];passes={};pos=0;object_mode=self.globalattrs.get('scriptorder')=='standard'
        while pos<len(body):
            while pos<len(body) and body[pos].isspace():pos+=1
            if pos==len(body):break
            m=re.match(r'pass\s+(\w+)',body[pos:]);require(m,'Expected pass declaration')
            pname=m[1];require(pname not in passes,'Duplicate pass '+pname);pos+=m.end();pa,pos=annotation(body,pos)
            while pos<len(body) and body[pos].isspace():pos+=1
            require(body[pos]=='{','Expected pass body');end=close(body,pos,'{','}');states=body[pos+1:end];pos=end+1
            shaders={};flags={}
            for state in states.split(';'):
                if not state.strip():continue
                k,sep,v=state.partition('=');require(sep,'Invalid pass state');k=k.strip().lower();v=v.strip()
                if k in ('vertexshader','pixelshader'):
                    m=re.fullmatch(r'compile\s+(?:vs|ps)_\w+\s+(\w+)\s*\(\s*\)',v)
                    require(m,'Unsupported shader compile expression '+v);shaders[k]=m[1]
                elif k in ('zenable','zwriteenable','alphatestenable','alphablendenable','cullmode','srcblend','destblend','blendop'):
                    require(k not in ('zenable','zwriteenable','alphatestenable','alphablendenable') or v.lower() in ('true','false'),'Invalid boolean render state '+k)
                    flags[k]=v.lower()
                else:raise EffectError('Unsupported render state: '+k)
            require(set(shaders)=={'vertexshader','pixelshader'},'Each pass must specify both shaders')
            require(object_mode or flags.get('zenable','false')=='false' and flags.get('zwriteenable','false')=='false','Postprocess depth testing is unsupported')
            require(not object_mode or flags.get('zenable','true')=='true' and flags.get('zwriteenable','true')=='true','Object effects currently require depth test/write enabled')
            require(flags.get('alphatestenable','false')=='false','Use clip() rather than legacy alpha-test state')
            require(flags.get('cullmode','none')=='none','Postprocess CullMode must be None')
            require(flags.get('blendop','add')=='add','Only additive blend operation supported')
            src,dst=flags.get('srcblend','srcalpha'),flags.get('destblend','invsrcalpha')
            factors={'zero':0,'one':1,'srcalpha':2,'invsrcalpha':3,'destcolor':4,'invsrccolor':5,'destalpha':6,'invdestalpha':7}
            require(src in factors and dst in factors,'Unsupported blend factor')
            passes[pname]=dict(name=pname,ann=attrs(pa),vs=shaders['vertexshader'],ps=shaders['pixelshader'],blend=flags.get('alphablendenable','false')=='true',src=factors[src],dst=factors[dst])
        if object_mode:
            require(self.globalattrs.get('scriptclass','object')=='object','Standard effects must be object class')
            require(not ann.get('script') and all(not p['ann'].get('script') for p in passes.values()),'Object effect Script/offscreen scheduling not implemented')
            self.scene=None;self.steps=[dict(p,target='$object',clear=False,color=[0,0,0,0]) for p in passes.values()]
            require(self.steps,'Object effect contains no passes')
            return self
        require('script' in ann,'Technique requires a Script annotation')
        target='$output';depth='';scene=None;steps=[];clear=[0.,0.,0.,0.];initialized=set();pendingclear=False
        textures={t['name']:t for t in self.textures}
        def execute(script,nested=False):
            nonlocal target,depth,scene,pendingclear,clear
            for k,v in commands(script):
                if k in ('rendercolortarget','rendercolortarget0'):
                    require(not pendingclear or (v or '$output')==target,'Clear must be consumed by a draw or scene capture before changing targets')
                    target=v or '$output';require(target=='$output' or target in textures and textures[target]['semantic']=='RENDERCOLORTARGET','Unknown color target '+target)
                elif k=='renderdepthstenciltarget':
                    require(not v or v in textures and textures[v]['semantic']=='RENDERDEPTHSTENCILTARGET','Unknown depth target '+v);depth=v
                elif k=='clearsetcolor':
                    m=re.search(r'^#define\s+'+re.escape(v)+r'\s+\((.*?)\)\s*$', '\n'.join(self.pieces),re.M)
                    require(m,'ClearSetColor requires literal static/const global '+v);clear=numbers(m[1],4)
                elif k=='clearsetdepth':pass
                elif k=='clear':
                    require(v.lower() in ('color','depth'),'Unknown clear kind '+v)
                    if v.lower()=='color':pendingclear=True
                elif k=='scriptexternal':
                    require(not nested and not steps and v.lower()=='color' and scene is None,'ScriptExternal must capture initial scene color once')
                    require(target!='$output','ScriptExternal needs a named scene texture');scene=target;initialized.add(scene);pendingclear=False
                elif k=='pass':
                    require(not nested and v in passes,'Invalid or recursive Pass '+v)
                    p=passes[v];before=len(steps);execute(p['ann'].get('script','Draw=Buffer;'),True)
                    require(len(steps)==before+1,'Exactly one Draw=Buffer per pass supported')
                    steps[-1].update({x:p[x] for x in ('name','vs','ps','blend','src','dst')})
                elif k=='draw':
                    require(nested and v.lower()=='buffer','Only fullscreen Draw=Buffer supported')
                    require(not depth,'Draw=Buffer must unbind depth target')
                    require(target!=scene,'Cannot overwrite scene capture')
                    steps.append(dict(target=target,clear=pendingclear,color=clear.copy()));initialized.add(target);pendingclear=False
                else:raise EffectError('Unsupported Script command: '+k)
        execute(ann['script']);require(scene is not None,'No ScriptExternal=Color scene capture');require(steps and steps[-1]['target']=='$output','Last pass must write the output')
        require(textures[scene]['ratio']==[1.,1.],'Scene capture must use full viewport ratio')
        require(textures[scene]['format'] in ('A8R8G8B8','X8R8G8B8'),'Scene capture requires RGBA8 input')
        self.scene=scene;self.steps=steps
        return self

    def hlsl(self,step):
        header='struct RMEConstants{float4 data[15];};\n#ifdef RME_VULKAN\n[[vk::push_constant]] ConstantBuffer<RMEConstants> pc;\n#else\nConstantBuffer<RMEConstants> pc:register(b0);\n#endif\nSamplerState rmeSampler:register(s8);\n'
        for i,p in enumerate(self.constants):header+='#define '+p['name']+' (pc.data['+str(i)+'].'+'xyzw'[:p['count']]+')\n'
        for name,index in self.matrices.items():header+='#define '+name+' float4x4('+','.join('pc.data['+str(index+r)+']' for r in range(4))+')\n'
        for i,t in enumerate(t for t in self.textures if t['semantic']!='RENDERDEPTHSTENCILTARGET'):header+='Texture2D<float4> '+t['name']+':register(t'+str(i)+');\n'
        for name,tex in self.samplers:
            require(any(t['name']==tex and t['semantic']!='RENDERDEPTHSTENCILTARGET' for t in self.textures),'Unsupported depth/external sampler '+name)
            header+='#define '+name+' '+tex+'\n'
        header+='float4 rmeSample(Texture2D<float4> t,float2 uv){return t.Sample(rmeSampler,uv);}\nfloat4 rmeSampleLod(Texture2D<float4> t,float4 uv){return t.SampleLevel(rmeSampler,uv.xy,uv.w);}\n'
        code='\n'.join(self.pieces)
        code=re.sub(r'\bsampler2D\b','Texture2D<float4>',code)
        code=re.sub(r'\btex2Dlod\s*\(','rmeSampleLod(',code);code=re.sub(r'\btex2D\s*\(','rmeSample(',code)
        return header+code+'\n'+self.wrapper(step['vs'],step['ps'])

def run(args):
    result=subprocess.run([str(x) for x in args],capture_output=True,text=True,encoding='utf-8',errors='replace')
    require(result.returncode==0,'Shader compiler failed:\n'+result.stdout+result.stderr)

def compile_effect(source,out,dxc,vkdxc,technique=None):
    out.mkdir(parents=True,exist_ok=True)
    pre=out/'preprocessed.fx'
    run([dxc,'-P',pre,source])
    text=pre.read_text(encoding='utf-8-sig');text=re.sub(r'^\s*#(?:line|\s*\d).*$', '',text,flags=re.M)
    model=Compiler(text).parse().plan(technique)
    targets=[t for t in model.textures if t['semantic']!='RENDERDEPTHSTENCILTARGET']
    object_mode=model.globalattrs.get('scriptorder')=='standard'
    # Shader reflection prunes unused texture declarations, avoiding render-target read/write aliasing.
    for i,p in enumerate(model.steps):
        hlsl=out/(str(i)+'.hlsl');hlsl.write_text(model.hlsl(p),encoding='utf-8')
        for backend,compiler in (('dx',dxc),('vk',vkdxc)):
            for stage,entry in (('vs','VSMain'),('ps','PSMain')):
                args=[compiler,'-T',stage+'_6_0','-E',entry,'-HV','2021','-O3',hlsl,'-Fo',out/(str(i)+'.'+stage+'.'+backend)]
                if backend=='vk':args+=['-spirv','-fspv-target-env=vulkan1.3','-D','RME_VULKAN=1']+(['-fvk-invert-y'] if stage=='vs' else [])
                if backend=='dx':args+=['-Fc',out/(str(i)+'.'+stage+'.asm')]
                run(args)
        assembly=(out/(str(i)+'.ps.asm')).read_text()
        p['bindings']=[(j,t['name']) for j,t in enumerate(targets) if re.search(r'^;\s+'+re.escape(t['name'])+r'\s+texture\b.*\bt'+str(j)+r'\b',assembly,re.M)]
    known={model.scene}|{t['name'] for t in targets if object_mode}|({'$object'} if object_mode else set());knownformats={'A8R8G8B8':'rgba8','X8R8G8B8':'rgba8','A16B16G16R16F':'rgba16','A32B32G32R32F':'rgba32'}
    lines=['RME_MME_OBJECT 1' if object_mode else 'RME_MME 1', 'sampler '+('repeat' if model.address=='WRAP' else 'clamp'), 'filter '+('linear' if model.filter=='LINEAR' else 'nearest'), 'mips '+str(int(model.mips!='NONE'))]
    q=lambda x:json.dumps(x,ensure_ascii=False)
    for p in model.constants:lines.append('constant '+q(p['name'])+' '+q(p['semantic'])+' '+str(p['count'])+' '+' '.join(str(x) for x in p['default']))
    for t in targets:
        require(t['format'] in knownformats,'Invalid color format '+t['format'])
        lines.append('texture '+q(t['name'])+' '+q({'MATERIALTEXTURE':'material','TOONTEXTURE':'toon','SPHEREMAP':'sphere'}[t['semantic']] if object_mode else 'scene' if t['name']==model.scene else knownformats[t['format']])+' '+' '.join(str(x) for x in t['ratio']))
    for i,p in enumerate(model.steps):
        for slot,name in p['bindings']:
            require(name!=p['target'],'Pass samples its own target: '+p['name'])
            require(name in known,'Read before write: '+name)
        require(not p['blend'] or p['clear'] or p['target'] in known,'Blending into undefined target: '+p['name'])
        known.add(p['target'])
        fmt='rgba8' if p['target'] in ('$output','$object') else knownformats[next(t['format'] for t in targets if t['name']==p['target'])]
        lines.append('pass '+q(p['name'])+' '+q(p['target'])+' '+q(fmt)+' '+str(i)+' '+str(int(p['clear']))+' '+str(int(p['blend']))+' '+str(p['src'])+' '+str(p['dst'])+' '+' '.join(str(x) for x in p['color']))
        for slot,name in p['bindings']:lines.append('bind '+str(slot)+' '+q(name))
        lines.append('end')
    lines.append('done')
    package=out/'effect.rmefx';package.write_text('\n'.join(lines)+'\n',encoding='utf-8')
    (out/'report.json').write_text(json.dumps({'source':str(source.resolve()),'passes':len(model.steps),'parameters':model.constants,'textures':targets},indent=2),encoding='utf-8')
    return package

def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('source',type=Path);parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--dxc',type=Path,default=Path(r'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe'))
    parser.add_argument('--vulkan-dxc',type=Path,default=Path(r'C:\VulkanSDK\1.4.350.0\Bin\dxc.exe'));parser.add_argument('--technique')
    args=parser.parse_args()
    try: print(compile_effect(args.source.resolve(),args.output.resolve(),args.dxc,args.vulkan_dxc,args.technique))
    except (EffectError,OSError,ValueError) as error:
        args.output.mkdir(parents=True,exist_ok=True)
        (args.output/'compile_error.txt').write_text(str(error),encoding='utf-8')
        print('MME compile error:',error,file=sys.stderr);return 1
    return 0
if __name__=='__main__':sys.exit(main())
