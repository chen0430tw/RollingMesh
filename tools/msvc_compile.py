"""Emit Ninja's stable include prefix from MSVC /sourceDependencies JSON.

The compiler's localized /showIncludes text is never parsed. Other compiler
output and the compiler exit status are preserved.
"""
import json,os,subprocess,sys,tempfile
from pathlib import Path

def main():
    command=sys.argv[1:]
    if not command:raise ValueError('missing compiler command')
    destination=None
    for index,arg in enumerate(command):
        if arg.lower() in ('/fo','-fo') and index+1<len(command):destination=command[index+1]
        elif arg.lower().startswith(('/fo','-fo')):destination=arg[3:]
    if not destination:raise ValueError('missing MSVC object output')
    folder=Path(destination).resolve().parent
    if not folder.is_relative_to(Path.cwd().resolve()):raise ValueError('object must be inside the build directory')
    command=[arg for arg in command if arg.lower() not in ('/showincludes','-showincludes')]
    descriptor,name=tempfile.mkstemp(prefix='.rme-deps-',suffix='.json',dir=folder);os.close(descriptor)
    try:
        result=subprocess.run(command+['/sourceDependencies',name],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        sys.stdout.buffer.write(result.stdout)
        if result.returncode:return result.returncode
        data=json.loads(Path(name).read_text(encoding='utf-8-sig'))['Data']
        includes=data['Includes']
        if not isinstance(includes,list)or any(not isinstance(p,str)for p in includes):raise ValueError('invalid compiler dependency JSON')
        for dependency in includes:sys.stdout.buffer.write(('Note: including file: '+dependency+'\n').encode('utf-8'))
        sys.stdout.buffer.flush();return 0
    finally:
        Path(name).unlink(missing_ok=True)
if __name__=='__main__':
    try:sys.exit(main())
    except Exception as error:print('RME compiler dependency error: '+str(error),file=sys.stderr);sys.exit(2)
