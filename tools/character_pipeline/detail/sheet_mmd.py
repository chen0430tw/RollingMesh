from PIL import Image;import sys
s=sys.argv[1];o=Image.new('RGB',(2880,1440))
for i in range(6):o.paste(Image.open(f'{s}b{i}.png').convert('RGB'),(i*480,0))
for i in range(8):o.paste(Image.open(f'{s}f{i}.png').convert('RGB'),(i*360,720))
o.crop((0,0,2880,1080)).save(sys.argv[2])
