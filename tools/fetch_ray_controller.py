"""Fetch the pinned real Ray controller model for optional compatibility checks."""
import hashlib
from pathlib import Path
from urllib.request import urlopen
REV='218a91cd1c53f49850b2772ebbcb98bf258e75b1'
ROOT=Path(__file__).resolve().parents[1]
DEST=ROOT/'vulkan/assets/MMD/Ray/ray_controller.pmx'
def main():
 with urlopen('https://raw.githubusercontent.com/ray-cast/ray-mmd/'+REV+'/ray_controller.pmx',timeout=60) as response:data=response.read()
 if DEST.exists():
  if DEST.read_bytes()!=data:raise RuntimeError('Preserving modified local controller: '+str(DEST))
 else:
  DEST.parent.mkdir(parents=True,exist_ok=True)
  with DEST.open('xb') as output:output.write(data)
 print('Ray controller ready:',DEST,'sha256='+hashlib.sha256(data).hexdigest())
if __name__=='__main__':main()
