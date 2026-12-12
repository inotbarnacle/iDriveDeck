#!/usr/bin/env python3
"""Add the shared native accent bar to iDriveDeck's NBT Evo app archives."""
import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import re
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile

from PIL import Image, ImageDraw

SWATCH_SIZE = (116, 76)


def themed_images(data, palette, image_first, swatches=None, width=1260):
    reserved = {f'{image_first+i}.png' for i in range(len(palette))}
    reserved.update(swatches or {})
    result = BytesIO()
    with ZipFile(result, 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        if data:
            with ZipFile(BytesIO(data)) as previous:
                for entry in previous.namelist():
                    if entry not in reserved:
                        archive.writestr(entry, previous.read(entry))
        for i, rgb in enumerate(palette):
            picture = BytesIO()
            Image.new('RGBA', (width, 3), (*bytes.fromhex(rgb), 255)).save(picture, format='PNG')
            archive.writestr(f'{image_first+i}.png', picture.getvalue())
        for name, rgb in (swatches or {}).items():
            width_px, height_px = SWATCH_SIZE
            image = Image.new('RGBA', SWATCH_SIZE)
            ImageDraw.Draw(image).rounded_rectangle((2, 2, width_px-3, height_px-3), radius=8,
                                                    fill='#'+rgb, outline='#c0c3c8', width=1)
            picture = BytesIO()
            image.save(picture, format='PNG')
            archive.writestr(name, picture.getvalue())
    return result.getvalue()


def add_appearance_swatches(data, palette):
    root = ET.fromstring(data)
    app = root.find('pluginApp')
    models = app.find('models')
    image_first = 65000
    swatches = {}
    for index, rgb in enumerate(palette):
        model_id = str(image_first + index)
        if models.find(f'imageIdModel[@id="{model_id}"]') is None:
            ET.SubElement(models, 'imageIdModel', id=model_id, imageId=model_id)
        swatches[f'{model_id}.png'] = rgb

    for state in app.findall('hmiStates/hmiState'):
        if state.get('id') not in {'101', '102'}:
            continue
        components = state.find('components')
        for button in components.findall('button'):
            action = int(button.get('action'))
            if 30 <= action < 46:
                index = action - 29
            elif 60 <= action < 76:
                index = action - 59
            elif 80 <= action <= 83:
                index = action - 63
            elif 90 <= action <= 93:
                index = action - 73
            else:
                continue
            button.set('imageModel', str(image_first+index))
    ET.indent(root, space='  ')
    return ET.tostring(root, encoding='UTF-8', xml_declaration=True), swatches


def add_accent_bar(data, model_id, image_first, width=1260):
    root = ET.fromstring(data)
    app = root.find('./pluginApp')
    models = app.find('./models')
    marker = models.find(f'./imageIdModel[@id="{model_id}"]')
    if marker is not None:
        if marker.get('imageId') != str(image_first):
            raise ValueError('Native accent model collides with an existing model')
        return data
    existing_ids = {element.get('id') for element in app.iter() if element.tag != 'property'}
    if str(model_id) in existing_ids:
        raise ValueError('Native accent model ID is already used')
    ET.SubElement(models, 'imageIdModel', id=str(model_id), imageId=str(image_first))
    for i, state in enumerate(app.findall('./hmiStates/hmiState'), 1):
        if state.get('id') == '64800':
            continue
        length = model_id + i
        if length > 65535 or str(length) in existing_ids:
            raise ValueError('Native accent component ID is already used')
        components = state.find('./components')
        if components is None:
            components = ET.SubElement(state, 'components')
        marker = ET.Element('image', id=str(length), model=str(model_id))
        props = ET.SubElement(marker, 'properties')
        for identifier, value in ((20, 0), (21, 2), (9, width), (10, 3)):
            ET.SubElement(props, 'property', id=str(identifier), value=str(value))
        components.append(marker)
    ET.indent(root, space='  ')
    return ET.tostring(root, encoding='UTF-8', xml_declaration=True)


def add_image_db(data, app):
    root = ET.fromstring(data)
    params = root.find('./config/parameters')
    if params.find('./ImageDBFile') is not None:
        return data
    ET.SubElement(params, 'ImageDBFile').text = f'{{pluginDir}}/{app}_ALL_Images.zip'
    ET.indent(root, space='  ')
    return ET.tostring(root, encoding='UTF-8', xml_declaration=True)


def theme_package(package, native, palette, model_id, image_first):
    with ZipFile(package) as archive:
        files = {name: archive.read(name) for name in archive.namelist()
                 if not name.endswith('/') and name not in {'SHA256SUMS', 'BUILD.json'}}
    apps = sorted({name.split('/')[0] for name in files if name.endswith('.manifest')})
    for app in apps:
        layout = f'{app}/{app}.xml'
        manifest = f'{app}/{app}.manifest'
        library = f'{app}/lib{app}.so'
        images = f'{app}/{app}_ALL_Images.zip'
        swatches = None
        width = 700 if app == 'DeckAppearance' else 1260
        if app == 'DeckAppearance':
            files[layout] = (native / 'manifests' / f'{app}.xml').read_bytes()
            files[f'{app}/deck-accent-qnx'] = (native / 'out/deck-accent-qnx').read_bytes()
            files[layout], swatches = add_appearance_swatches(files[layout], palette)
        files[layout] = add_accent_bar(files[layout], model_id, image_first, width)
        files[manifest] = add_image_db(files[manifest], app)
        files[library] = (native / 'out' / Path(library).name).read_bytes()
        files[images] = themed_images(files.get(images), palette, image_first, swatches, width)
    staging = package.with_suffix('.themed')
    with ZipFile(staging, 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        sums = []
        for name, data in sorted(files.items()):
            archive.writestr(name, data)
            sums.append(f'{sha256(data).hexdigest()}  {name}\n')
        archive.writestr('SHA256SUMS', ''.join(sums))
    staging.replace(package)


def accent_colors(declaration):
    table = declaration.split('id6_accent_presets[] = {', 1)[1].split('};', 1)[0]
    fallback = re.search(r'id6_default_accent = 0x([0-9a-f]+)', declaration)[1]
    return [fallback, *re.findall(r'"([0-9A-F]{6})"', table)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('repo', type=Path)
    parser.add_argument('packages', nargs='+')
    args = parser.parse_args()
    native = args.repo / 'source/native'
    declaration = (native / 'src/common/deck_accent.h').read_text()
    palette = accent_colors(declaration)
    model_id = int(re.search(r'id6_accent_model = (\d+)', declaration)[1])
    image_first = int(re.search(r'id6_accent_image_first = (\d+)', declaration)[1])
    for package in args.packages:
        theme_package(args.repo / 'packages' / f'{package}.zip', native, palette, model_id, image_first)


if __name__ == '__main__':
    main()
