import sys
from PIL import Image
s=Image.new('RGB',(2600,1960),(200,208,220))
d=sys.argv[1]
for r,p in enumerate('pq'):
    y=r*980
    for i in range(5):s.paste(Image.open(f'{d}/{p}_b{i}.png').convert('RGB'),(i*520,y))
    for i in range(8):s.paste(Image.open(f'{d}/{p}_f{i}.png').convert('RGB').resize((325,325)),(i*325,y+645))
s.save(sys.argv[2])
