"""只校验隔离会话里已经显示的窗口及控件内容。"""
from pathlib import Path
import json
import os
import sys
from PIL import Image, ImageDraw, ImageFont

work = Path(os.environ["WORK"])
assert os.environ["LINUXSHUN_NESTED"] == "1" and Path.home() == work/"home"
mode, *args = sys.argv[1:]
if mode == 'draw':
    image = Image.new('RGB',(480,240),'#ef8124')
    draw = ImageDraw.Draw(image)
    draw.rectangle((14,56,466,184),fill='white')
    draw.text((240,120),'LinuxShun 2026',font=ImageFont.truetype('DejaVuSans.ttf',44),fill='black',anchor='mm')
    image.save(args[0])
    sys.exit(0)

if mode == 'loaded':
    image=Image.open(work/'desktop.png').convert('RGB')
    orange=sum(n for n,(r,g,b) in image.getcolors(1<<24) if r>208 and 92<g<168 and b<84)
    sys.exit(0 if orange>500 else 'The picture has not appeared in Dolphin')

state=json.loads((work/'view.json').read_text())
if mode.startswith('images_'):
    image=Image.open(work/'desktop.png').convert('RGB')
    pixels=[(x,y) for y in range(image.height) for x in range(image.width)
            if (lambda r,g,b:r>208 and 92<g<168 and b<84)(*image.getpixel((x,y)))]
    print(f'{mode} picture pixels: {len(pixels)}')
    assert pixels
    x,y=zip(*pixels)
    if mode=='images_pin':
        assert len(pixels)>42000 and max(y)-min(y)>=220
    elif mode=='images_hang':
        assert sum(v<155 for v in y)>240
    else:
        assert len(pixels)>4000
    sys.exit(0)
if mode=='model':
    image=Image.open(work/'desktop.png').convert('RGB')
    # FBX 测试立方体在窗口中央，至少两面有不同的灰度。
    colors=image.crop((330,240,730,570)).getcolors(1000000)
    shades=[p for n,p in colors if n>4500 and 50<p[0]<180 and max(p)-min(p)<12]
    assert len(shades)>=2,shades
    sys.exit(0)
if mode == 'hidden':
    ok=not state['launcher']
elif mode == 'layout':
    ok=state['launcher'] and state['screen']==args[1] and state['panel']==(args[0]!='box') and state['filled']==(args[0]=='full')
elif mode=='preview':
    ok=state['preview']==args[0] and state['title']==Path(args[0]).name
elif mode=='rows':
    ok=state['launcher'] and any(args[0] in row for row in state['rows'])
else:
    ok=state['launcher'] and (mode=='launcher' or state[mode]==args[0])
sys.exit(0 if ok else 1)
