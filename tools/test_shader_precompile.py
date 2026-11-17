"""Budget and actual DXC cache correctness; fixtures never modify project or SDK sources."""
import argparse,concurrent.futures,json,math,sys,tempfile,threading,time,unittest
from pathlib import Path
from unittest import mock
import shader_precompile as sc
ROOT=Path(__file__).resolve().parents[1]
DXC=Path(r'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe')
VKDXC=Path(r'C:\VulkanSDK\1.4.350.0\Bin\dxc.exe')
class Tests(unittest.TestCase):
 def setUp(self):
  base=ROOT/'out/profiling/shader_precompile';base.mkdir(parents=True,exist_ok=True)
  self.temp=tempfile.TemporaryDirectory(prefix='test-',dir=base);self.root=Path(self.temp.name);self.addCleanup(self.temp.cleanup)
 def test_curve(self):
  b=sc.InverseBudget(6,1,2);self.assertEqual([b.jobs(i)for i in range(10)],[6,4,3,3,2,2,2,2,2,1])
  values=[b.value(i)for i in range(100)];self.assertTrue(all(a>=c>=1 for a,c in zip(values,values[1:])))
  self.assertEqual(b.jobs(100000),1)
  for args in ((0,1,2),(2,3,1),(3,0,1),(3,1,0),(33,1,1),(3,1,float('nan'))):
   with self.assertRaises(ValueError):sc.InverseBudget(*args)
 def test_scheduler_bounds_and_failure(self):
  lock=threading.Lock();active=0;peak=0
  def fake(job,cache):
   nonlocal active,peak
   with lock:active+=1;peak=max(peak,active)
   time.sleep(.01)
   with lock:active-=1
   if job.get('bad'):raise sc.ShaderError('fixture failure')
   return dict(name=job['output'],cache_hit=False)
  jobs=[dict(output=str(self.root/f'{i}.dx'))for i in range(15)]
  with mock.patch.object(sc,'compile_job',fake):report=sc.precompile(jobs,self.root,sc.InverseBudget(4,1,1))
  self.assertLessEqual(peak,4);self.assertGreater(peak,1);self.assertTrue(report['complete']);self.assertEqual(len(report['jobs']),15)
  widths=[r['jobs']for r in report['rounds']];self.assertTrue(all(a>=b for a,b in zip(widths,widths[1:])))
  jobs[0]['bad']=True;path=self.root/'failed.json'
  with mock.patch.object(sc,'compile_job',fake),self.assertRaises(sc.ShaderError):sc.precompile(jobs,self.root,sc.InverseBudget(4,1,1),path)
  self.assertFalse(json.loads(path.read_text())['complete']);self.assertEqual(active,0)
 def fixture(self,backend='dx',stage='ps'):
  folder=self.root/'含中文';folder.mkdir(exist_ok=True)
  self.inc=folder/'constant.hlsli';self.inc.write_text('static const float value=.25;\n',encoding='utf-8')
  self.source=folder/'shader.hlsl';self.source.write_text('#include "constant.hlsli"\n#ifndef SCALE\n#define SCALE 1\n#endif\nfloat4 VSMain(uint i:SV_VertexID):SV_Position{return float4(0,0,0,1);}\nfloat4 PSMain():SV_Target{return float4(value*SCALE,0,0,1);}\n',encoding='utf-8')
  return dict(source=str(self.source),output=str(self.root/f'output.{stage}.{backend}'),stage=stage,entry='VSMain'if stage=='vs'else'PSMain',backend=backend,compiler=str(VKDXC if backend=='vk'else DXC))
 def test_real_cold_warm_dependency_and_defines(self):
  job=self.fixture();cache=self.root/'cache';cold=sc.compile_job(job,cache);self.assertFalse(cold['cache_hit']);data=Path(job['output']).read_bytes();stamp=Path(job['output']).stat().st_mtime_ns
  warm=sc.compile_job(job,cache);self.assertTrue(warm['cache_hit']);self.assertEqual(cold['key'],warm['key']);self.assertEqual(data,Path(job['output']).read_bytes());self.assertEqual(stamp,Path(job['output']).stat().st_mtime_ns)
  self.assertTrue(any(Path(d)==self.inc.resolve()for d in cold['dependencies']))
  self.inc.write_text('static const float value=.75;\n',encoding='utf-8');changed=sc.compile_job(job,cache);self.assertFalse(changed['cache_hit']);self.assertNotEqual(cold['key'],changed['key'])
  defined=sc.compile_job(dict(job,defines=['SCALE=2']),cache);self.assertFalse(defined['cache_hit']);self.assertNotEqual(changed['key'],defined['key'])
 def test_relocated_generated_source_uses_same_cache(self):
  job=self.fixture();cache=self.root/'cache';a=sc.compile_job(job,cache)
  other=self.root/'second-location';other.mkdir();source=other/'shader.hlsl';source.write_bytes(self.source.read_bytes());(other/'constant.hlsli').write_bytes(self.inc.read_bytes())
  b=sc.compile_job(dict(job,source=str(source),output=str(other/'shader.dx')),cache)
  self.assertTrue(b['cache_hit']);self.assertEqual(a['key'],b['key'])
 def test_two_backends_and_reflection_cache(self):
  dx=self.fixture();dx['assembly']=str(self.root/'shader.asm');a=sc.compile_job(dx,self.root/'cache');asm=Path(dx['assembly']).read_bytes();self.assertTrue(asm)
  Path(dx['assembly']).unlink();b=sc.compile_job(dx,self.root/'cache');self.assertTrue(b['cache_hit']);self.assertEqual(asm,Path(dx['assembly']).read_bytes())
  vk=dict(dx,backend='vk',compiler=str(VKDXC),output=str(self.root/'shader.vk'));vk.pop('assembly');c=sc.compile_job(vk,self.root/'cache');self.assertNotEqual(a['key'],c['key']);self.assertTrue(sc.valid_bytecode(Path(vk['output']).read_bytes(),'vk'))
 def test_corruption_recovers_and_failure_keeps_good_output(self):
  job=self.fixture();cache=self.root/'cache';a=sc.compile_job(job,cache);entry=cache/a['key'][:2]/(a['key']+'.rmesc');entry.write_bytes(b'broken cache')
  b=sc.compile_job(job,cache);self.assertFalse(b['cache_hit']);good=Path(job['output']).read_bytes()
  self.source.write_text('float4 PSMain():SV_Target { invalid syntax !!! }',encoding='utf-8')
  with self.assertRaises(sc.ShaderError):sc.compile_job(job,cache)
  self.assertEqual(good,Path(job['output']).read_bytes())
 def test_compiler_and_profile_are_in_key(self):
  job=self.fixture();cache=self.root/'cache';a=sc.compile_job(job,cache)
  b=sc.compile_job(dict(job,stage='vs',entry='VSMain'),cache);self.assertNotEqual(a['key'],b['key'])
  original=sc.compiler_identity(job['compiler'])
  with mock.patch.object(sc,'compiler_identity',return_value=original+[('version-test','changed')]):c=sc.compile_job(job,cache)
  self.assertNotEqual(a['key'],c['key']);self.assertFalse(c['cache_hit'])
 def test_duplicate_outputs_rejected(self):
  with self.assertRaises(sc.ShaderError):sc.precompile([{'output':str(self.root/'same')},{'output':str(self.root/'same')}],self.root,sc.InverseBudget())
if __name__=='__main__':unittest.main()
