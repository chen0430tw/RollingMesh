# {display} PES 2021 模组设置（只需 Python 3，不用装别的库）
#   python setup.py --player 12345                      换成要替换的球员 ID
#   python setup.py --boots 2180                        换球鞋编号
#   python setup.py --common-package D:\x\common_package.fpk   用你自己游戏里的文件生成隐藏腿部的版本
import argparse,struct,sys
from pathlib import Path
R=Path(__file__).resolve().parent/'livecpk'
C=R/'{name}PES2021/Asset/model/character';H=R/'{name}PES2021-HideKit/Asset/model/character'
HIDE=('socks_short.fmdl','thigh_short.fmdl','pants_in_sub.fmdl')
def move(old,new):
    if old==new:return
    if new.exists():sys.exit(f'已经存在，不覆盖：{new}')
    new.parent.mkdir(parents=True,exist_ok=True);old.rename(new);print('已改为',new)
def only(ps,what):
    ps=list(ps)
    if len(ps)!=1:sys.exit(f'应该正好有一个{what}文件夹，现在有 {len(ps)} 个')
    return ps[0]
def patch(src): # 原文件其余内容原样保留，只把三个部件指向末尾的空模型
    b=bytearray(src.read_bytes());stub=(H/'uniform/nocloth/#Win/pants_016.fmdl').read_bytes()
    if b[:6]!=b'foxfpk' or b[6]!=0 or struct.unpack_from('<I',b,10)[0]!=len(b):sys.exit('这不是完整的 fpk 文件（可能还处于 cpk 压缩状态，请用解包工具正常导出）')
    b+=bytes(-len(b)%16);at=len(b);b+=stub+bytes(-len(stub)%16);done=[]
    for i in range(struct.unpack_from('<I',b,36)[0]):
        e=48+48*i;so,=struct.unpack_from('<I',b,e+16);sl,=struct.unpack_from('<I',b,e+24);n=bytes(b[so:so+sl]).decode('utf8','replace').rsplit('/',1)[-1]
        if n in HIDE:struct.pack_into('<I',b,e,at);struct.pack_into('<I',b,e+8,len(stub));done.append(n)
    if sorted(done)!=sorted(HIDE):sys.exit(f'没有找齐要替换的部件，只找到 {done}；没有写出文件')
    struct.pack_into('<I',b,10,len(b));out=H/'#Win/common_package.fpk'
    if out.exists() and out.samefile(src):sys.exit('请指定游戏原版导出的文件，不要指定本工具生成的文件')
    out.parent.mkdir(parents=True,exist_ok=True);out.write_bytes(b);print('已生成',out)
a=argparse.ArgumentParser();a.add_argument('--player',type=int);a.add_argument('--boots',type=int);a.add_argument('--common-package',type=Path);v=a.parse_args()
if v.player is None and v.boots is None and v.common_package is None:a.print_help()
if v.player is not None:move(only((C/'face/real').iterdir(),'球员'),C/f'face/real/{v.player}')
if v.boots is not None: # 贴图留在 k2180，模型里写的就是这个路径
    move(only((p.parent for p in (C/'boots').glob('k*/#Win/boots.fpk')),'球鞋模型'),C/f'boots/k{v.boots:04d}/#Win')
if v.common_package:patch(v.common_package)
