"""输出设置页里第一个打开着的开关的纵坐标。开关打开时是一段强调色。"""
from PIL import Image

im = Image.open('desktop.png').convert('RGB')
start = None
for y in range(185,740):
    r,g,b = im.getpixel((894,y))
    on = r<90 and 90<g<150 and b>140
    if on and start is None:
        start = y
    if not on and start is not None:
        if 12 <= y-start <= 24:
            print((start+y)//2)
            break
        start = None
else:
    raise SystemExit('No switch is on')
