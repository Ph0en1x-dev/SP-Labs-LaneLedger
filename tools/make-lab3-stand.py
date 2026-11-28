#!/usr/bin/env python3
"""Create an isolated measurement stand without changing stock port 4464."""
import argparse, hashlib, json, shutil
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument('destination',type=Path);p.add_argument('--mode',type=int,choices=[0,1,2,3,4,6],required=True)
a=p.parse_args();root=Path(__file__).resolve().parents[1];out=a.destination.resolve();out.mkdir(parents=True,exist_ok=True)
for name in ['firmware.elf','firmware.hex']:
    shutil.copy2(root/'firmware/build'/name,out/name)
for name in ['fixture.chip.json','fixture.wasm']:
    shutil.copy2(root/'tools/lab3-fixture'/name,out/('fixture.json' if name=='fixture.chip.json' else name))
d=json.loads((root/'diagram.json').read_text())
d['parts']=[x for x in d['parts'] if x['id'] not in ['zoneA','zoneB','threshold','echoLink']]
for part in d['parts']:
    if part['id']=='trace':part.setdefault('attrs',{})['bufferSize']='10000000'
d['parts'].append({'type':'chip-fixture','id':'fixture','top':-200,'left':-200,'attrs':{'mode':str(a.mode)}})
d['connections']=[x for x in d['connections'] if not any(y.split(':')[0] in ['zoneA','zoneB','threshold','echoLink','trace'] for y in x[:2]) and x[0]!='$serialMonitor:TX']
for f,pin in [('TRIGA','PA6'),('ECHOA','PA7'),('TRIGB','PB0.1'),('ECHOB','PB10'),('ADC','PA0'),('SDA','PB9'),('TX','PA3')]:
    d['connections'].append([f'fixture:{f}',f'nucleo:{pin}','green',[]])
channels=['PA2','PA3','PA6','PA7','PB0.1','PB10','PA4','PA10']
for i,pin in enumerate(channels):d['connections'].append([f'nucleo:{pin}',f'trace:D{i}','gray',[]])
d['connections'].append(['trace:GND','nucleo:GND.1','black',[]])
(out/'diagram.json').write_text(json.dumps(d,ensure_ascii=False,indent=2)+'\n')
(out/'wokwi.toml').write_text('''[wokwi]
version=1
firmware="firmware.hex"
elf="firmware.elf"
rfc2217ServerPort=48462
vcdFile="capture.vcd"
[[chip]]
name="fixture"
binary="fixture.wasm"
''')
(out/'stand.json').write_text(json.dumps({'mode':a.mode,'source':str(root),'elf_sha256':hashlib.sha256((out/'firmware.elf').read_bytes()).hexdigest(),'channels':dict(enumerate(channels))},indent=2)+'\n')
print(out)
