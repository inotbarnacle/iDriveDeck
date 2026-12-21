"""Build independent full-screen control apps from their native RHMI action maps."""
import argparse
from copy import deepcopy
import json
from pathlib import Path
import re
from xml.etree import ElementTree as ET

from PIL import Image

native = Path(__file__).resolve().parent
generated = native / 'generated'
apps = [
    ('Bootmod3Suite', 40, 239, 243),
    ('MgFlasher', 41, 240, 242),
    ('XDriveControl', 42, 241, 241),
    ('HybridDeck', 43, 242, 240),
    ('SportDeck', 44, 246, 239),
    ('DPFDeck', 45, 247, 238),
    ('DeckAppearance', 46, 248, 217),
]


def item(parent, tag, **attrs):
    return ET.SubElement(parent, tag, {name:str(value) for name, value in attrs.items()})


def position(button, x, y, width, height):
    properties = item(button,'properties')
    for key, value in zip((20,21,9,10), (x,y,width,height)):
        item(properties,'property',id=key,value=value)


def caption(value):
    return value.replace('–','-').replace('—','-')


CAPTIONS = {
    # Bootmod3 Suite
    'Exhaust flap': '排气阀',
    'Active Sound': '主动声浪',
    'Burbles': '回火',
    'OEM control': '原厂控制',
    'Request open': '请求打开',
    'Request closed': '请求关闭',
    'Off': '关',
    'On': '开',
    'Aggression 4': '强度 4',
    'Aggression 8': '强度 8',
    'Aggression 12': '强度 12',
    # DPFDeck
    'DPFDeck settings': 'DPFDeck 设置',
    'Delta pressure': '压差',
    'Inlet pressure': '入口压力',
    'Outlet pressure': '出口压力',
    'Inlet temperature': '入口温度',
    'Outlet temperature': '出口温度',
    'Soot, ash and last regeneration: unavailable': '碳烟、灰分和上次再生：不可用',
    'Inlet/outlet pressure reference: unknown': '进/出口压力基准：未知',
    'Show bank 1': '显示气缸列 1',
    'Show bank 2': '显示气缸列 2',
    'Metric: mbar / C': '公制：mbar / C',
    'Imperial: psi / F': '英制：psi / F',
    'Show regeneration status': '显示再生状态',
    'Hide regeneration status': '隐藏再生状态',
    # iDrive Appearance
    'iDrive Appearance': 'iDrive 外观',
    'Factory UI': '原厂界面',
    'iDriveDeck UI': 'iDriveDeck 界面',
    'Factory accent': '原厂主题色',
    'Default accent': '默认主题色',
    'Toggle snow': '切换下雪效果',
    'Toggle rain': '切换下雨效果',
    'Restart iDrive': '重启 iDrive',
    'App themes': '应用主题',
    'iDriveDeck themes': 'iDriveDeck 主题',
    'Default': '默认',
    'CarPlay Style': 'CarPlay 风格',
    'HUD Minimal': 'HUD 极简',
    'CarPlay Style backgrounds': 'CarPlay 风格背景',
    'Blue Dark': '蓝色-深', 'Blue Light': '蓝色-浅',
    'Brown Dark': '棕色-深', 'Brown Light': '棕色-浅',
    'Dark Blue Dark': '深蓝-深', 'Dark Blue Light': '深蓝-浅',
    'Green Dark': '绿色-深', 'Green Light': '绿色-浅',
    'Grey Dark': '灰色-深', 'Grey Light': '灰色-浅',
    'Hero Dark': '主视觉-深', 'Hero Light': '主视觉-浅',
    'Purple Dark': '紫色-深', 'Purple Light': '紫色-浅',
    'Red Dark': '红色-深', 'Red Light': '红色-浅',
    'Teal Dark': '青色-深', 'Teal Light': '青色-浅',
    # HybridDeck
    'Refresh': '刷新',
    'HV charge': '高压电池电量',
    'Battery power': '电池功率',
    'Battery health': '电池健康',
    'Pack voltage': '电池电压',
    'Pack current': '电池电流',
    'Battery coolant': '电池冷却液',
    'Engine coolant': '发动机冷却液',
    '12 V module voltage': '12V 模组电压',
    # MG Flasher
    'Refresh current settings': '刷新设置',
    'DME profile for Custom Code 7.3-7.3.4': 'DME 配置',
    'Switchable maps': '可切换程序',
    'Max Cooling': '最大冷却',
    'Antilag RPM': '偏时点火转速',
    'Valet mode': '代客模式',
    'Ethanol override': '乙醇含量覆盖',
    'Ethanol override value': '乙醇值',
    'Radiator flap (Gen 2)': '散热器格栅',
    'DME profile': 'DME 配置',
    'Gen 1 (A2L starts with R0 or R1)': '一代 (A2L 以 R0 或 R1 开头)',
    'Gen 2 (A2L starts with R4 or F4)': '二代 (A2L 以 R4 或 F4 开头)',
    'Disable live controls': '禁用实时控制',
    'OEM': '原厂',
    'App Slider': '应用滑块',
    'Level 1': '级别 1',
    'Level 2': '级别 2',
    'Level 3': '级别 3',
    'Closed': '关闭',
    'Open': '打开',
    'Select the profile for MG Custom Code 7.3-7.3.4.': '选择 MG Custom Code 7.3-7.3.4 的配置文件。',
    # SportDeck
    'Power max (HP)': '最大功率 (HP)',
    'Torque max (Nm)': '最大扭矩 (Nm)',
    'Units: Metric': '单位：公制',
    'Units: Imperial': '单位：英制',
    'Reset Peak G': '重置峰值 G',
    'Oil temp': '机油温度',
    'Boost': '增压',
    'Oil press': '机油压力',
    'Coolant': '冷却液',
    'Power': '功率',
    'Torque': '扭矩',
    'G-force': 'G 值',
    'Lateral': '横向',
    'Longitudinal': '纵向',
    # xDrive Control
    'xDrive Control': 'xDrive 控制',
    'Refresh mode': '刷新模式',
    'Request rear-wheel drive': '切换为后轮驱动',
    'Restore all-wheel drive': '恢复四轮驱动',
    'Confirm rear-wheel drive': '确认切换为后轮驱动',
    'In Park, parking brake set. Engine off, or running on F-series DSC_25.':
        '挂 P 挡并拉起手刹。发动机关闭，或 F 系列 DSC_25 可保持运转。',
    'Confirm all-wheel drive': '确认恢复四轮驱动',
}


def translate(value):
    if not value:
        return value
    if value in CAPTIONS:
        return CAPTIONS[value]
    match = re.fullmatch(r'([\d,]+) RPM', value)
    if match:
        return match.group(1) + ' 转'
    match = re.fullmatch(r'Map (\d+)', value)
    if match:
        return '程序 ' + match.group(1)
    match = re.fullmatch(r'Map slot (\d+)', value)
    if match:
        return '程序槽 ' + match.group(1)
    return value


mg_root_captions = {
    'Refresh settings': '刷新设置',
    'DME profile': 'DME 配置',
    'Ethanol value': '乙醇值',
    'Radiator flap': '散热器格栅',
}


def generate(source):
    rows = []
    buttons = []
    definitions = []
    for name, kind, connector, weight in apps:
        full = 'ID6Full' + name
        tree = ET.parse(source/'manifests'/f'{name}.xml')
        for node in tree.iter():
            if node.get('text') is not None:
                node.set('text', translate(caption(node.get('text'))))
        root = tree.find('pluginApp')
        root.set('applicationWeight',str(weight))
        actions = root.find('actions')
        for state in root.findall('hmiStates/hmiState'):
            state_id = int(state.get('id'))
            components = state.find('components')
            options = state.find('optionComponents')
            if options is not None:
                for button in list(options.findall('button')):
                    options.remove(button)
                    components.append(button)
                state.remove(options)
            for image in components.findall('image'):
                components.remove(image)
            palette = name == 'DeckAppearance' and state_id in (101, 102)
            wallpaper = name == 'DeckAppearance' and state_id == 104
            themes = name == 'DeckAppearance' and state_id == 103
            if name == 'MgFlasher' and state_id == 100:
                map_buttons = root.findall("hmiStates/hmiState[@id='101']/components/button")
                navigation = components.find("button[@action='11']")
                components.remove(navigation)
                for offset, original in enumerate(map_buttons):
                    button = deepcopy(original)
                    button.set('id',str(3990+offset))
                    components.insert(offset,button)
            controls = [c for c in components if c.tag in ('button', 'checkbox')]
            maps = (4 if name == 'Bootmod3Suite' and state_id == 100 else
                    5 if name == 'MgFlasher' and state_id in (100,101) else 0)
            title = state.get('text',name)
            if name == 'XDriveControl' and state_id == 100:
                title = 'xDrive 控制'
            hint = next((label.get('text') for label in components.findall('label') if label.get('text')), '')
            models = [int(label.get('model')) for label in components.findall('label') if label.get('model')]
            status_model = models[0] if models else 0
            if name == 'MgFlasher' and state_id == 190:
                hint = '选择 MG Custom Code 7.3-7.3.4 的配置文件。'
            if name == 'HybridDeck':
                status_model = 58
                hint = ''
            if name == 'SportDeck':
                status_model = 70 if state_id != 100 else 69
                hint = ''
            if name == 'DPFDeck':
                status_model = 56 if state_id == 100 else 58
                hint = ''
            if name == 'XDriveControl':
                status_model = 50
                if state_id == 100:
                    result = components.find('label[@model="50"]')
                    result.remove(result.find('properties'))
                    position(result, 48, 375, 1184, 70)
            start = len(buttons)
            for offset, button in enumerate(controls):
                action = int(button.get('action'))
                text = button.get('text')
                if not text and name == 'Bootmod3Suite' and 21 <= action <= 24:
                    text=f'Map {action-20}'
                if not text and name == 'MgFlasher' and 21 <= action <= 25:
                    text=f'Map slot {action-21}'
                if not text and not palette:
                    raise ValueError(f'{name} page {state_id}: action {action} needs a caption')
                remote_id = 8000+len(buttons)
                display_text = caption(text) if text else ''
                if name == 'MgFlasher' and state_id == 100:
                    display_text = mg_root_captions.get(display_text, display_text)
                buttons.append((remote_id, display_text, 0))
                item(actions,'raAction',id=remote_id)
                if text:
                    button.set('text',text)
                button.set('selectAction',str(remote_id))
                button.attrib.pop('imageModel',None)
                properties = button.find('properties')
                if properties is not None:
                    button.remove(properties)
                if offset < maps:
                    width = (590-10*(maps-1))//maps
                    position(button,2*(26+offset*(width+10)),50,2*width,138)
                elif maps:
                    columns = 3 if name == 'Bootmod3Suite' else 4
                    width = (590-10*(columns-1))//columns
                    index = offset-maps
                    position(button,2*(26+(index%columns)*(width+10)),206+50*(index//columns),2*width,44)
                elif name == 'XDriveControl':
                    position(button, 2*316, 2*(49+46*offset), 2*300, 76)
                elif palette:
                    position(button,64+232*(offset%5),86+78*(offset//5),210,64)
                elif wallpaper:
                    position(button,40+200*(offset%6),78+108*(offset//6),188,100)
                elif themes:
                    position(button,48+592*(offset%2),90+156*(offset//2),572,144)
                elif name == 'SportDeck' and state_id == 100:
                    position(button,48+237*offset,364,226,58)
                elif name == 'DPFDeck' and state_id == 100:
                    position(button,936,365,296,56)
                elif len(controls) <= 12:
                    position(button,62+565*(offset%2),100+48*(offset//2),545,43)
            rows.append((kind,state_id,status_model,start,len(controls),maps,caption(title),caption(hint)))
        manifest = (source/'manifests'/f'{name}.manifest').read_text()
        manifest = manifest.replace(f'<name>{name}</name>',f'<name>{full}</name>')
        manifest = manifest.replace(f'/'+name, f'/'+full)
        manifest = re.sub(r'<id>\d+</id>',f'<id>{connector}</id>',manifest,count=1)
        manifest = re.sub(r'(?m)^[ \t]*<ImageDBFile>[^<]*</ImageDBFile>[ \t]*$', '', manifest)
        (generated/f'{full}.manifest').write_text(manifest.rstrip()+'\n')
        ET.indent(tree,space='  ')
        tree.write(generated/f'{full}.xml',encoding='utf-8',xml_declaration=True)
        definitions.append(f'{full} {name} {kind}\n')
    hud_menu = native.parent.parent/'hud-deck/extended/plugin/HUDDeck.xml'
    if hud_menu.exists():
        for state in ET.parse(hud_menu).findall('pluginApp/hmiStates/hmiState'):
            components=state.find('components')
            controls=[c for c in components if c.tag in ('button','checkbox')]
            labels=[c for c in components if c.tag=='label' and c.get('model')]
            status_model=int(labels[0].get('model')) if labels else 0
            hint=next((c.get('text') for c in components if c.tag=='label' and c.get('text')), '')
            start=len(buttons)
            toggle_models={21:51,22:52,25:55,26:56,340:63}
            for control in controls:
                model=toggle_models.get(int(control.get('action')),0)
                buttons.append((int(control.get('selectAction')),caption(control.get('text')),model))
            rows.append((47,int(state.get('id')),status_model,start,len(controls),0,caption(state.get('text')),caption(hint)))
    (generated/'companions.txt').write_text(''.join(definitions))
    with (generated/'companions.h').open('w') as out:
        out.write('/* Generated by generate-companions.py. */\n')
        out.write('struct companion_button { unsigned select; const char *label; unsigned model; };\n')
        out.write('struct companion_page { unsigned kind, id, status_model, first, count, maps; const char *title, *hint; };\n')
        for name, items in [('companion_buttons',buttons),('companion_pages',rows)]:
            struct_name='companion_button' if name=='companion_buttons' else 'companion_page'
            out.write(f'static const struct {struct_name} {name}[] = {{\n')
            for values in items:
                out.write('    {'+', '.join(json.dumps(value,ensure_ascii=False) if isinstance(value,str) else str(value) for value in values)+'},\n')
            out.write('};\n')
        out.write('''static inline const struct companion_page *companion_lookup(unsigned kind,unsigned id) {
    for (unsigned i=0;i<sizeof companion_pages/sizeof companion_pages[0];++i)
        if (companion_pages[i].kind==kind && companion_pages[i].id==id) return &companion_pages[i];
    return 0;
}
''')
    with (generated/'companion_logos.h').open('w') as out:
        for name in ('mg-flasher','bootmod3'):
            with Image.open(native/'images'/f'{name}-wordmark.png') as source:
                rgba=source.convert('RGBA')
                rgba.thumbnail((268,44),Image.Resampling.LANCZOS)
            symbol=name.replace('-','_')
            out.write(f'enum {{ {symbol}_width={rgba.width}, {symbol}_height={rgba.height} }};\n')
            out.write(f'static const unsigned char {symbol}_rgba[] = {{\n')
            data=rgba.tobytes()
            for i in range(0,len(data),32):
                out.write('    '+', '.join(map(str,data[i:i+32]))+',\n')
            out.write('};\n')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('standard_native',type=Path)
    generate(parser.parse_args().standard_native)
