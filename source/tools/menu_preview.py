"""Attach static My Vehicle focus artwork to a native RHMI plugin."""
import math
from io import BytesIO
from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image, ImageDraw

ART = Path(__file__).resolve().parents[1] / 'fullscreen/native/images'
LOGOS = {'MhdMaps': 'mhd-logo.png', 'Bootmod3Suite': 'bootmod3-wordmark.png',
         'Bm3Maps': 'bootmod3-wordmark.png', 'MgFlasher': 'mg-flasher-wordmark.png'}
SIZE = (400, 300)
WHITE, GREY, ACCENT = '#e2e8ec', '#687783', '#ef8956'


def artwork(app):
    name = app.removeprefix('ID6Full')
    image = Image.new('RGBA', SIZE)
    if name in LOGOS:
        with Image.open(ART / LOGOS[name]) as src:
            logo = src.convert('RGBA')
            logo = logo.crop(logo.getbbox())
            logo.thumbnail((326, 170), Image.Resampling.LANCZOS)
            image.alpha_composite(logo, ((SIZE[0]-logo.width)//2, (SIZE[1]-logo.height)//2))
    else:
        image = Image.new('RGBA', (960, 600))
        d = ImageDraw.Draw(image)
        def line(points, color=WHITE, w=4):
            d.line([(round(x*2), round(y*2)) for x,y in points], fill=color, width=w*2, joint='curve')
        def box(bounds, color=GREY, w=3, radius=7):
            d.rounded_rectangle(tuple(round(v*2) for v in bounds), radius=radius*2, outline=color, width=w*2)
        def arc(bounds, start, end, color=WHITE, w=4):
            d.arc(tuple(round(v*2) for v in bounds), start, end, fill=color, width=w*2)
        def ring(cx,cy,r,color,w=3): arc((cx-r,cy-r,cx+r,cy+r),0,360,color,w)
        if name in ('BoostDeck','ShiftDeck','WarmDeck'):
            if name == 'WarmDeck':
                for i,h in enumerate((38,65,83)):
                    x=166+i*61
                    box((x,80,x+27,207),GREY,3,12)
                    line([(x+13,196),(x+13,196-h)],ACCENT,9)
            else:
                arc((147,65,333,251),140,400,GREY,8)
                arc((147,65,333,251),140,303,ACCENT,8)
                for i in range(9):
                    a=math.radians(140+32.5*i)
                    line([(240+r*math.cos(a),158+r*math.sin(a)) for r in (72,80)],WHITE,2)
                line([(240,158),(277,103)],WHITE,5)
                ring(240,158,6,ACCENT,5)
                if name=='ShiftDeck':
                    for i in range(7): line([(185+i*17,205),(195+i*17,205)],ACCENT if i<5 else GREY,5)
        elif name=='SportDeck':
            for r in (31,60,88): ring(240,147,r,GREY,2)
            line([(147,147),(333,147)],GREY,2); line([(240,54),(240,240)],GREY,2)
            ring(271,122,9,ACCENT,7)
        elif name == 'DeckAppearance':
            box((115,78,365,220),WHITE,3,18)
            if name=='DeckAppearance':
                for i,color in enumerate(('#9b88d2','#81a9d9','#8fc5bb','#e1b478',ACCENT)):
                    line([(161+i*35,122),(161+i*35,174)],color,15)
            else:
                line([(145,165),(195,165),(218,129),(278,129),(295,113),(335,113)],ACCENT,5)
                line([(148,187),(207,187)],GREY,3)
        elif name in ('RoadJet','LaunchDeck'):
            for sign in (-1,1):
                line([(240+sign*20,94),(240+sign*105,221)],WHITE,4)
                for y in (115,147,190): line([(240+sign*(y-86)*.35,y),(240+sign*(y-77)*.35,y+9)],GREY,2)
            if name=='RoadJet': line([(216,164),(239,121),(264,164),(240,154),(216,164)],ACCENT,4)
            else:
                for i in range(3): ring(207+i*33,66,8,ACCENT,6)
        elif name in ('EngineCodes','DPFDeck'):
            if name=='EngineCodes':
                line([(144,117),(169,117),(180,99),(258,99),(273,116),(298,116),(313,136),(334,136),(334,190),(310,190),(296,201),(178,201),(155,181),(144,181),(144,117)],WHITE,4)
                line([(198,84),(241,84)],GREY,4); line([(242,124),(226,151),(249,151),(236,177)],ACCENT,5)
            else:
                box((165,105,314,196),WHITE,4,15)
                for i in range(6): line([(178+i*21,184),(192+i*21,117)],GREY,3)
                for x in (135,319): line([(x,146),(x+23,146)],ACCENT,5)
        elif name in ('HybridDeck','XDriveControl'):
            if name=='HybridDeck':
                box((153,97,315,201),WHITE,5,12); box((318,128,331,169),GREY,3)
                line([(247,107),(210,156),(239,156),(223,192),(265,139),(235,139)],ACCENT,4)
            else:
                for y in (91,200):
                    line([(182,y),(298,y)],GREY,5)
                    for x in (174,298): box((x-8,y-19,x+8,y+19),WHITE,4)
                line([(240,91),(240,200)],ACCENT,6); ring(240,146,9,WHITE,5)
        elif name in ('BEAMer','Beamer'):
            arc((145,95,260,205),80,278,WHITE,5)
            line([(210,96),(221,148),(211,204)],WHITE,4)
            for i in range(4): line([(240,113+24*i),(314,100+24*i)],ACCENT,4)
        elif name=='ID6LibraryLab':
            box((152,107,328,210),WHITE,4,12)
            line([(240,62),(240,157),(216,133)],ACCENT,5); line([(240,157),(264,133)],ACCENT,5)
        else:
            for i in range(3):
                box((150,93+40*i,330,113+40*i),GREY,3)
                line([(154,103+40*i),(202+i*38,103+40*i)],ACCENT,4)
        image = image.crop((80, 0, 880, 600)).resize(SIZE, Image.Resampling.LANCZOS)
    out=BytesIO()
    image.save(out,format='PNG',optimize=True)
    return out.getvalue()


def add_preview(layout, manifest, images, name):
    root = ET.fromstring(layout)
    app = root.find('pluginApp')
    entry = app.find('entryButton')
    if entry.get('previewModel') == '64803':
        image = app.find('./hmiStates/hmiState[@id="64800"]/components/image[@id="64804"]')
        for key, value in ((9, SIZE[0]), (10, SIZE[1]), (20, 6), (21, 54)):
            image.find(f'properties/property[@id="{key}"]').set('value', str(value))
        return (ET.tostring(root, encoding='utf-8', xml_declaration=True), manifest,
                preview_images(images, name))
    if any(el.get('id') in {'64800','64801','64803','64804'} for el in app.iter() if el.tag != 'property'):
        raise ValueError(f'Preview ID already used in {name}')
    entry.set('previewModel','64803')
    models=app.find('models')
    ET.SubElement(models,'imageIdModel',id='64801',imageId='64802')
    ET.SubElement(models,'raPreviewModel',id='64803',modelType='StatePreview',previewState='64800')
    state=ET.SubElement(app.find('hmiStates'),'hmiState',id='64800')
    image=ET.SubElement(ET.SubElement(state,'components'),'image',id='64804',model='64801')
    props=ET.SubElement(image,'properties')
    for k,v in ((3,'true'),(9,SIZE[0]),(10,SIZE[1]),(20,6),(21,54)):
        ET.SubElement(props,'property',id=str(k),value=str(v))
    config=ET.fromstring(manifest)
    params=config.find('./config/parameters')
    if params.find('ImageDBFile') is None:
        ET.SubElement(params,'ImageDBFile').text=f'{{pluginDir}}/{name}_ALL_Images.zip'
    for tree in (root,config): ET.indent(tree,space='  ')
    return (ET.tostring(root,encoding='utf-8',xml_declaration=True),
            ET.tostring(config,encoding='utf-8',xml_declaration=True),preview_images(images,name))


def preview_images(images, name):
    buf=BytesIO()
    with ZipFile(buf,'w',ZIP_DEFLATED) as out:
        if images:
            with ZipFile(BytesIO(images)) as old:
                for item in old.infolist():
                    if item.filename != '64802.png': out.writestr(item,old.read(item))
        out.writestr(ZipInfo('64802.png'),artwork(name),compress_type=ZIP_DEFLATED)
    return buf.getvalue()


def preview_directory(directory):
    app=directory.name
    files=[directory / (app+suffix) for suffix in ('.xml','.manifest','_ALL_Images.zip')]
    result=add_preview(files[0].read_bytes(),files[1].read_bytes(),files[2].read_bytes() if files[2].exists() else None,app)
    for path,data in zip(files,result): path.write_bytes(data)
