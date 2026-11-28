#!/usr/bin/env python3
"""Package this owner's selected binary and inputs into an isolated Wokwi stand."""
import argparse, hashlib, json, shutil
from pathlib import Path

p=argparse.ArgumentParser()
p.add_argument('destination',type=Path)
p.add_argument('--lab',type=int,choices=[3,4],required=True)
p.add_argument('--baseline',choices=['original','common'],default='common')
p.add_argument('--mode',type=int,choices=[0,1,3,6],default=0)
p.add_argument('--tick',type=int,choices=[100,1000],default=1000)
p.add_argument('--diag',type=int,default=0)
p.add_argument('--port',type=int,default=48500)
p.add_argument('--channels',choices=['application','os'],default='application')
a=p.parse_args();root=Path(__file__).resolve().parents[1];out=a.destination.resolve()
out.mkdir(parents=True,exist_ok=True)
binary=(root/'docs/evidence/lab3/frozen' if a.baseline=='original' else root/'firmware/build-lab3-common') if a.lab==3 else root/f'firmware/build-lab4-t{a.tick}-d{a.diag}'
for name in ['firmware.elf','firmware.hex','firmware.map']:
    shutil.copy2(binary/name,out/name)
for name,target in [('fixture.chip.json','fixture.json'),('fixture.wasm','fixture.wasm'),('fixture.chip.c','fixture.chip.c')]:
    shutil.copy2(root/'tools/lab3-fixture'/name,out/target)
d=json.loads((root/'diagram.json').read_text())
exclude=['zoneA','zoneB','threshold','echoLink','trace','osTrace']
d['parts']=[x for x in d['parts'] if x['id'] not in exclude]
d['parts'] += [
    {'type':'chip-fixture','id':'fixture','top':-200,'left':-200,'attrs':{'mode':str(a.mode)}},
    {'type':'wokwi-logic-analyzer','id':'trace','top':300,'left':-300,'attrs':{'bufferSize':'10000000'}},
]
d['connections']=[x for x in d['connections'] if not any(y.split(':')[0] in exclude for y in x[:2]) and x[0]!='$serialMonitor:TX']
for f,pin in [('TRIGA','PA6'),('ECHOA','PA7'),('TRIGB','PB0.1'),('ECHOB','PB10'),('ADC','PA0'),('SDA','PB9')]:
    d['connections'].append([f'fixture:{f}',f'nucleo:{pin}','green',[]])
# Same UART source as the final Lab3 scenarios: fixture except RFC2217 S3.
if a.mode==6:d['connections'].append(['$serialMonitor:TX','nucleo:PA3','green',[]])
else:d['connections'].append(['fixture:TX','nucleo:PA3','green',[]])
channels=['PA2','PA3','PA6','PA7','PB0.1','PB10','PA4','PA10']
for i,pin in enumerate(channels):d['connections'].append([f'nucleo:{pin}',f'trace:D{i}','gray',[]])
d['connections'].append(['trace:GND','nucleo:GND.1','black',[]])
os_channels=['PB5','PB3','PB6','PB7','PA9','PA8','PB4','PA2']
channel_mode='application'
if a.lab==4 and (a.channels=='os' or a.diag):
    channel_mode='os-primary'
    d['connections']=[x for x in d['connections'] if not any(str(y).startswith('trace:D') for y in x[:2])]
    for i,pin in enumerate(os_channels):d['connections'].append([f'nucleo:{pin}',f'trace:D{i}','blue',[]])
    for part in d['parts']:
        if part['id']=='trace':part['attrs']['bufferSize']='30000000'
(out/'diagram.json').write_text(json.dumps(d,ensure_ascii=False,indent=2)+'\n')
(out/'wokwi.toml').write_text(f'''[wokwi]
version=1
firmware="firmware.hex"
elf="firmware.elf"
rfc2217ServerPort={a.port}
vcdFile="capture.vcd"
[[chip]]
name="fixture"
binary="fixture.wasm"
''')
(out/'stand.json').write_text(json.dumps({'lab':a.lab,'baseline':a.baseline if a.lab==3 else None,'mode':a.mode,'tick':a.tick,'diag':a.diag,
    'source':str(root),'port':a.port,'channel_mode':channel_mode,'elf_sha256':hashlib.sha256((out/'firmware.elf').read_bytes()).hexdigest(),
    'channels':dict(enumerate(channels)),'os_channels':dict(enumerate(os_channels)) if a.lab==4 else {},
    'task_tags':{'0':'IDLE/other','1':'zones','2':'bmp','3':'io'}},indent=2)+'\n')
print(out)
