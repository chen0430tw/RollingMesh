"""Meaningful parser/graph rejection tests; GPU effects are tested separately."""
import unittest
from pathlib import Path
from compile_mme import Compiler, EffectError, uncomment, close
ROOT=Path(__file__).resolve().parents[1]
SCREEN=(ROOT/'effects/mme/screen.fxsub').read_text(encoding='utf-8-sig')
SOURCE=(ROOT/'effects/mme/cinematic.fx').read_text(encoding='utf-8-sig').replace('#include "screen.fxsub"',SCREEN)
class CompilerTests(unittest.TestCase):
 def model(self,source=SOURCE):return Compiler(source).parse().plan()
 def test_four_pass_graph(self):
  m=self.model();self.assertEqual(len(m.steps),4);self.assertEqual(m.scene,'Scene');self.assertEqual(m.steps[-1]['target'],'$output');self.assertEqual(m.steps[1]['target'],'BlurX')
 def test_object_semantics(self):
  m=self.model((ROOT/'effects/mme/rim_toon.fx').read_text(encoding='utf-8-sig'));self.assertEqual(m.steps[0]['target'],'$object');self.assertEqual(m.constants[0]['semantic'],'WORLDVIEWPROJECTION_0');self.assertIn('float4x4',m.hlsl(m.steps[0]))
 def test_unsupported_script(self):
  with self.assertRaisesRegex(EffectError,'Unsupported Script command'):self.model(SOURCE.replace('Pass=Extract;','LoopByCount=3;Pass=Extract;'))
 def test_feedback(self):
  with self.assertRaisesRegex(EffectError,'overwrite scene'):self.model(SOURCE.replace('RenderColorTarget=Bright;Draw=Buffer','RenderColorTarget=Scene;Draw=Buffer'))
 def test_unknown_state(self):
  with self.assertRaisesRegex(EffectError,'render state'):self.model(SOURCE.replace('ZEnable=false;','FogEnable=true;ZEnable=false;',1))
 def test_invalid_boolean(self):
  with self.assertRaisesRegex(EffectError,'boolean'):self.model(SOURCE.replace('ZEnable=false;','AlphaBlendEnable=banana;ZEnable=false;',1))
 def test_unhandled_semantic(self):
  with self.assertRaisesRegex(EffectError,'semantic'):self.model(SOURCE.replace('TIME_UNUSED','TIME_UNUSED')+'\nfloat Unsupported:MOUSEPOSITION;')
 def test_postprocess_matrix_rejected(self):
  with self.assertRaisesRegex(EffectError,'semantic'):self.model(SOURCE+'\nfloat4x4 matrix:WORLD;')
 def test_mixed_samplers_rejected(self):
  with self.assertRaisesRegex(EffectError,'Mixed'):self.model(SOURCE.replace('AddressU=CLAMP;AddressV=CLAMP;', 'AddressU=WRAP;AddressV=WRAP;',1))
 def test_scene_scale(self):
  with self.assertRaisesRegex(EffectError,'full viewport'):self.model(SOURCE.replace('ViewportRatio={1,1}', 'ViewportRatio={.5,.5}'))
 def test_unknown_target(self):
  with self.assertRaisesRegex(EffectError,'Unknown color target'):self.model(SOURCE.replace('RenderColorTarget=Bright;', 'RenderColorTarget=Missing;'))
 def test_unclosed_annotation(self):
  with self.assertRaises(EffectError):self.model(SOURCE.replace('> = 0.8;', '= 0.8;',1))
 def test_lexical_string_comments(self):
  s=uncomment('"//not-comment" /* { } */ { "}" }');self.assertIn('"//not-comment"',s);start=s.index('{');self.assertEqual(close(s,start,'{','}'),len(s)-1)
 def test_control_binding(self):
  m=self.model(SOURCE+'\nfloat Light:CONTROLOBJECT<string name="ray_controller.pmx";string item="SunLight+";>;')
  p=m.constants[-1];self.assertEqual(p['control']['object'],'ray_controller.pmx');self.assertEqual(p['control']['item'],'SunLight+')
 def test_controller_name_required(self):
  with self.assertRaisesRegex(EffectError,'requires name'):self.model(SOURCE+'\nfloat Light:CONTROLOBJECT<string item="SunLight+";>;')
 def mrt_source(self):
  import re
  upstream=(ROOT/'third_party/ray_mmd/gbuffer.fxsub').read_text()
  struct=re.search(r'struct GbufferParam\s*\{[\s\S]*?\};',upstream)[0]
  return (ROOT/'effects/mme/mrt_gbuffer.fx').read_text(encoding='utf-8-sig').replace('#include "screen.fxsub"',SCREEN).replace('#include "ray_gbuffer_layout.fxsub"',struct)
 def test_mrt_outputs(self):
  m=self.model(self.mrt_source());self.assertEqual(m.steps[0]['targets'],['A','B','C','D']);self.assertIn('SV_Target3',m.hlsl(m.steps[0]))
 def test_mrt_slot_hole(self):
  with self.assertRaisesRegex(EffectError,'contiguous'):self.model(self.mrt_source().replace('RenderColorTarget2=C;',''))
 def test_duplicate_mrt_attachment(self):
  with self.assertRaisesRegex(EffectError,'Duplicate MRT'):self.model(self.mrt_source().replace('RenderColorTarget2=C;','RenderColorTarget2=B;'))
 def test_mrt_output_count(self):
  with self.assertRaisesRegex(EffectError,'output count'):self.model(self.mrt_source().replace('RenderColorTarget3=D;','').replace('RenderColorTarget3=;',''))
if __name__=='__main__':unittest.main()
