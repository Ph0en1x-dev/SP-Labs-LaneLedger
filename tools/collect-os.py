#!/usr/bin/env python3
"""Save diagnostic UART until completion/fatal; wall timeout is never a timing result."""
import argparse,hashlib,json,select,socket,time,os
from pathlib import Path
from datetime import datetime,timezone
p=argparse.ArgumentParser();p.add_argument('out',type=Path);p.add_argument('--port',type=int,default=48500)
p.add_argument('--timeout',type=int,default=120);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=True)
(a.out/'collector.pid').write_text(str(os.getpid()))
started=time.monotonic();sock=None
while time.monotonic()-started<120:
    try:sock=socket.create_connection(('127.0.0.1',a.port),1);break
    except OSError:time.sleep(.25)
uart=bytearray();telnet=0;reason='listener_timeout'
with (a.out/'transport.raw').open('wb') as raw,(a.out/'uart.log').open('wb') as log:
    if sock:
        reason='bounded_timeout';begin=time.monotonic()
        while time.monotonic()-begin<a.timeout:
            if not select.select([sock],[],[],1)[0]:continue
            data=sock.recv(65536)
            if not data:reason='transport_closed';break
            raw.write(data);raw.flush();clean=bytearray()
            for b in data:
                if telnet==0:
                    if b==255:telnet=1
                    else:clean.append(b)
                elif telnet==1:
                    if b==255:clean.append(b);telnet=0
                    elif b==250:telnet=3
                    else:telnet=2
                elif telnet==2:telnet=0
                elif telnet==3:
                    if b==255:telnet=4
                elif telnet==4:telnet=0 if b==240 else 3
            uart.extend(clean);log.write(clean);log.flush()
            text=uart.decode(errors='replace')
            if ('DIAG done ' in text or 'FATAL ' in text) and text.endswith('\n'):
                reason='diagnostic_terminal';break
        sock.close()
text=uart.decode(errors='replace');stand=json.loads((a.out/'stand.json').read_text())
result={'reason':reason,'finished_utc':datetime.now(timezone.utc).isoformat(),
    'boot_count':sum(s.startswith('BOOT ') for s in text.splitlines()),
    'done':any(s.startswith('DIAG done ') for s in text.splitlines()),
    'fatal':[s for s in text.splitlines() if s.startswith('FATAL ')],
    'elf_sha256':stand['elf_sha256'],'uart_sha256':hashlib.sha256(uart).hexdigest(),
    'note':'Timing from MCU/VCD only; wall timeout is an incomplete experiment.'}
(a.out/'OS.result.json').write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result))
