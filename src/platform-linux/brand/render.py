"""由 logo-master.png 和 logo-master-dark.png 生成亮、暗两套图标：各尺寸的程序图标、不带圆圈的小图标，以及托盘的单色蒙版。
换图标时只替换原图，再运行一次：python3 render.py（需要 Pillow）。两张原图同样大小、圆圈位置相同。"""
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = Path(__file__).resolve().parent
SIZES = (16, 22, 24, 32, 48, 64, 128, 256, 512)
PLAIN = 24  # 这个尺寸及以下圆圈只剩灰影，去掉
CENTER, RADIUS = (435.5, 452.5), 393  # 圆圈在原图里的圆心和半径


def without_ring(image):
    """只留企鹅：去掉光晕和星星，再擦掉圆圈两侧都空的部分，帽球和脚压住的地方不动。"""
    solid = image.getchannel('A').point(lambda v: 255 if v >= 200 else 0)
    pixels = solid.load()

    def at(radius, angle):
        return round(CENTER[0]+radius*math.cos(angle)), round(CENTER[1]+radius*math.sin(angle))
    free = [angle for angle in (math.radians(i/20) for i in range(7200))
            if not any(pixels[at(RADIUS+side, angle)] for side in (-18, 18))]
    for angle in free:
        for step in range(-34, 35):
            pixels[at(RADIUS+step/2, angle)] = 0
    ImageDraw.floodfill(solid, (round(CENTER[0]), round(CENTER[1])), 128)  # 与身体相连的部分
    body = solid.point(lambda v: 255 if v == 128 else 0)
    # 边缘的半透明像素跟着身体保留。
    soft = ImageChops.darker(image.getchannel('A'), body.filter(ImageFilter.MaxFilter(3)))
    result = image.copy()
    result.putalpha(ImageChops.lighter(body.filter(ImageFilter.GaussianBlur(0.6)).point(lambda v: v if v > 127 else 0), soft)
                    if soft.getextrema()[1] else body)
    return result


def scaled(image, size):
    small = image.convert('RGBa').resize((size, size), Image.LANCZOS).convert('RGBA')
    if size > 48:
        return small
    sharp = small.convert('RGB').filter(ImageFilter.UnsharpMask(radius=0.6, percent=60, threshold=0))
    sharp.putalpha(small.getchannel('A'))
    return sharp


def squared(image, box):
    side = max(box[2]-box[0], box[3]-box[1])
    square = Image.new(image.mode, (side, side))
    square.paste(image.crop(box), ((side-box[2]+box[0])//2, (side-box[3]+box[1])//2))
    return square


def mono(image):
    """深色、帽子围巾和橙色部分填实，米白部分镂空。"""
    mask = Image.new('L', image.size)
    out = mask.load()
    source = image.load()
    for y in range(image.height):
        for x in range(image.width):
            r, g, b, a = source[x, y]
            if a and (r*3+g*6+b < 1450 or r-b > 105):
                out[x, y] = a
    return mask


for suffix in ('', '-dark'):
    master = Image.open(HERE/f'logo-master{suffix}.png').convert('RGBA')
    bare = without_ring(master)
    box = bare.getchannel('A').point(lambda v: 255 if v > 32 else 0).getbbox()
    plain = squared(bare, box)
    folder = HERE/f'icons{suffix}'
    folder.mkdir(exist_ok=True)
    for size in SIZES:
        scaled(plain if size <= PLAIN else master, size).save(folder/f'{size}.png', optimize=True)
    scaled(plain, 256).save(HERE/f'logo-plain{suffix}.png', optimize=True)
    if not suffix:
        squared(mono(bare), box).resize((256, 256), Image.LANCZOS).save(HERE/'logo-mono.png', optimize=True)
