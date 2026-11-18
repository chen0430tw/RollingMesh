"""Check real Ninja dependencies for both C and C++ consumers."""
import argparse,subprocess
from pathlib import Path

def validate(build,ninja):
    entries={
        'CMakeFiles/test_gamepad.dir/tests/test_gamepad.cpp.obj':'include/rme/input/input.hpp',
        'CMakeFiles/rhi_viewer.dir/examples/rhi_viewer.cpp.obj':'include/rme/input/input.hpp',
        'CMakeFiles/rme_enet.dir/third_party/enet/peer.c.obj':'third_party/enet/include/enet/enet.h',
    }
    for target,expected in entries.items():
        result=subprocess.run([str(ninja),'-C',str(build),'-t','deps',target],capture_output=True)
        text=result.stdout.decode('utf-8','replace').replace('\\','/').lower()
        if result.returncode or expected not in text:raise RuntimeError('missing header dependency: '+target+' -> '+expected)
        print('PASS',target,'tracks',expected)
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--build',type=Path,required=True);parser.add_argument('--ninja',type=Path,required=True);args=parser.parse_args();validate(args.build,args.ninja)
