"""在默认 1024×768 虚拟输出中按程序图标的青蓝渐变底色定位菜单行，不依赖界面语言。"""
import sys
from PIL import Image

im = Image.open('desktop.png').convert('RGB')
assert im.size == (1024,768)


def body(x,y):
    r,g,b = im.getpixel((x,y))
    return r<60 and 85<g<175 and 135<b<200


# 图标 16 像素见方：左上偏青，右下偏蓝，中间是白圈。
items=[]
for y in range(40,744):
    for x in range(396,804):
        if body(x+1,y+5) and body(x+1,y+10) and body(x+13,y+3) and body(x+5,y+14):
            if sum(min(im.getpixel((x+i,y+j)))>200 for i in range(3,12) for j in range(3,12))>12 \
                    and (not items or y-items[-1][1]>15):
                items.append((x,y))
assert len(items)==int(sys.argv[1]), items
for x,y in items:
    print(f'{x+45},{y+8}')
