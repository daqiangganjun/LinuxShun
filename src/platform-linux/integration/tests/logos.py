"""在默认 1024×768 虚拟输出中按图标左上角红线定位菜单行，不依赖界面语言。"""
import sys
from PIL import Image

im = Image.open('desktop.png').convert('RGB')
assert im.size == (1024,768)


def red(x,y):
    r,g,b = im.getpixel((x,y))
    return r>235 and g<155 and b<160


items=[]
for y in range(40,744):
    for x in range(396,820):
        if red(x,y) and red(x+3,y) and red(x,y+3):
            r,g,b=im.getpixel((x,y+12))
            if b>185 and r<150 and (not items or y-items[-1][1]>15):
                items.append((x,y))
assert len(items)==int(sys.argv[1]), items
for x,y in items:
    print(f'{x+45},{y+8}')
