#!/usr/bin/env python3
"""Detached UART collector bounded by MCU time; emits evidence, never wall-time success."""
import argparse, hashlib, json, re, socket, time, select
from datetime import datetime, timezone
from pathlib import Path
import urllib.request

def fields(line):
    return {k:int(v) if v.isdigit() else v for k,v in re.findall(r'(\w+)=([^\s]+)',line)}

# A damaged wire row is evidence, never a timestamp or a usable measurement.
TAG_FIELDS = {
    'BMP': ('t_ms','fallback'), 'STATUS': ('t_ms','rx_drop','ore','tx_faults','records'),
    'MEM': ('t_ms','stack','stack_reserved','heap_used'), 'RESULT': ('t_us','dir','valid','stored'),
    'ACK': ('t_us','rx_us','latency_us'), 'ZONE': ('t_us',), 'FIRST': ('t_us',),
    'STAT': ('n','min_us','avg_us','max_us'), 'PERIOD': ('n','min_us','avg_us','max_us','missed')}
def decoded(line):
    tag=line.partition(' ')[0]
    data=fields(line)
    if tag in TAG_FIELDS and (any(not isinstance(data.get(k),int) for k in TAG_FIELDS[tag]) or
       any(not data.get(k) for k in {'STAT':('name',),'PERIOD':('name',),'FIRST':('sensor',),'RESULT':('kind',),'ACK':('cmd',)}.get(tag,()))):
        return None
    return data

def save_result(path, result):
    staging = path.with_suffix(".tmp")
    staging.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n")
    staging.replace(path)

def validate(log, target):
    # recv() may include the start of a row after the final complete timestamp.
    lines = log.rpartition("\n")[0].splitlines()
    times=[];boots=0;stats={};periods={};mem=[];results=[];ack=[];first={}
    bad_rows=0
    for line in lines:
        d=decoded(line)
        if d is None:
            bad_rows+=1
            continue
        if line.startswith('BOOT '):boots+=1
        if line.startswith(('BMP ','STATUS ','MEM ')) and 't_ms' in d:times.append(d['t_ms'])
        if line.startswith('STAT '):stats[d['name']]=d
        if line.startswith('PERIOD '):periods[d['name']]=d
        if line.startswith('MEM '):mem.append(d)
        if line.startswith('RESULT '):results.append(d)
        if line.startswith('ACK '):ack.append(d)
        if line.startswith('FIRST '):first[d['sensor']]=d['t_us']
    gaps=[b-a for a,b in zip(times,times[1:])]
    elapsed=times[-1]-times[0] if times else 0
    errors=[]
    if bad_rows:errors.append(f"malformed telemetry rows={bad_rows}")
    if any(line.startswith('FATAL ') for line in lines):errors.append('fatal firmware diagnostic')
    if boots!=1:errors.append(f'boot_count={boots}')
    if elapsed<target:errors.append(f'MCU interval {elapsed} < {target}')
    if any(x<0 or x>10000 for x in gaps):errors.append('MCU timestamp discontinuity')
    if not stats or not mem:errors.append('missing final stats/memory')
    if mem and times and times[-1]-mem[-1]['t_ms']>10000:errors.append('final metrics snapshot is stale')
    if mem and any(m['stack']>=m['stack_reserved'] for m in mem):errors.append('stack exhausted')
    if len(mem)>=2 and mem[-1]['heap_used']!=mem[0]['heap_used']:errors.append('heap growth')
    return {'valid':not errors,'errors':errors,'target_mcu_ms':target,'mcu_elapsed_ms':elapsed,
            'first_mcu_ms':times[0] if times else None,'last_mcu_ms':times[-1] if times else None,
            'max_gap_ms':max(gaps,default=0),'boot_count':boots,'stats':stats,'periods':periods,
            'memory':mem,'first_valid_us':first,'results':results,'acks':ack,
            'complete_ab':sum(r.get('kind')=='complete' and r.get('dir')==1 for r in results),
            'complete_ba':sum(r.get('kind')=='complete' and r.get('dir')==2 for r in results)}

def main():
    p=argparse.ArgumentParser();p.add_argument('out',type=Path);p.add_argument('--elf',required=True,type=Path)
    p.add_argument('--target-ms',required=True,type=int);p.add_argument('--port',default=48462,type=int)
    p.add_argument('--max-wall-seconds',default=28800,type=int);p.add_argument('--wake-file',type=Path)
    p.add_argument('--input-plan',type=Path)
    a=p.parse_args();a.out.mkdir(parents=True,exist_ok=True)
    start=time.monotonic();meta={'started_utc':datetime.now(timezone.utc).isoformat(),
        'elf':str(a.elf.resolve()),'elf_sha256':hashlib.sha256(a.elf.read_bytes()).hexdigest(),
        'port':a.port,'target_ms':a.target_ms};(a.out/'run.json').write_text(json.dumps(meta,indent=2)+'\n')
    (a.out/'collector.pid').write_text(str(__import__('os').getpid()))
    sock=None
    while time.monotonic()-start<300:
        try:sock=socket.create_connection(('127.0.0.1',a.port),2);break
        except OSError:time.sleep(0.5)
    if sock is None:raise RuntimeError('RFC2217 listener unavailable after 300s')
    sock.settimeout(2);buf=b'';uart=bytearray();telnet=0;pending='';first_ms=None;last_ms=None
    plan=json.loads(a.input_plan.read_text()) if a.input_plan else []
    plan_index=0;anchor_ms=None;anchor_wall=None
    txlog=(a.out/'transmitted.jsonl').open('w') if plan else None
    raw=(a.out/'transport.raw').open('wb');log=(a.out/'uart.log').open('wb')
    reason='wall_timeout';transport_errno=None;checkpoint_written=False
    receive=(a.out/'host-receive.jsonl').open('w')
    try:
        while time.monotonic()-start<a.max_wall_seconds:
            if plan:
                estimated=anchor_ms+(time.monotonic()-anchor_wall)*1000 if anchor_ms is not None else None
                while estimated is not None and plan_index<len(plan) and plan[plan_index]['at_ms']<=estimated:
                    item=plan[plan_index];payload=item['text'].encode('ascii');sock.sendall(payload)
                    txlog.write(json.dumps({'utc':datetime.now(timezone.utc).isoformat(),'estimated_mcu_ms':estimated,**item})+'\n');txlog.flush();plan_index+=1
                if not select.select([sock],[],[],0.002)[0]:continue
            try:data=sock.recv(65536)
            except socket.timeout:continue
            if not data:reason='transport_closed';break
            receive.write(json.dumps({'utc':datetime.now(timezone.utc).isoformat(),'monotonic_s':time.monotonic(),'bytes':len(data)})+'\n');receive.flush()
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
            pending+=clean.decode('utf-8',errors='replace')
            while '\n' in pending:
                line,pending=pending.split('\n',1)
                if line.startswith('FATAL '):
                    reason='firmware_fatal'
                    break
                if line.startswith(('BMP ','STATUS ','MEM ')):
                    d=decoded(line)
                    if d is not None and 't_ms' in d:
                        last_ms=d['t_ms']
                        if first_ms is None:first_ms=last_ms
                        if anchor_ms is None or last_ms>=anchor_ms:anchor_ms=last_ms;anchor_wall=time.monotonic()
                elif line.startswith(('ACK ','ZONE ','RESULT ')):
                    d=decoded(line)
                    if d is not None and 't_us' in d:
                        stamp=d['t_us']/1000
                        if anchor_ms is None or stamp>=anchor_ms:anchor_ms=stamp;anchor_wall=time.monotonic()
            if reason=='firmware_fatal':break
            if a.target_ms>=3600000 and not checkpoint_written and first_ms is not None and last_ms-first_ms>=180000:
                check=validate(uart.decode('utf-8',errors='replace'),180000)
                # Periodic status is sufficient here; the final full stats arrive
                # near the end of S2. Preserve this distinction in the checkpoint.
                check['errors']=[e for e in check['errors'] if e!='final metrics snapshot is stale']
                check['valid']=not check['errors']
                check.update(checkpoint_utc=datetime.now(timezone.utc).isoformat(),stage='first3min',elf_sha256=meta['elf_sha256'],metrics_snapshot_kind='initial_only; full stats at end of S2')
                save_result(a.out/'first3min.json',check);checkpoint_written=True
            if first_ms is not None and last_ms-first_ms>=a.target_ms+2000:
                reason='mcu_target';break
    except ConnectionError as error:
        reason='transport_error'
        transport_errno=error.errno
    finally:
        sock.close();raw.close();log.close();receive.close()
        if txlog:txlog.close()
    result=validate(uart.decode('utf-8',errors='replace'),a.target_ms)
    result.update(meta,finished_utc=datetime.now(timezone.utc).isoformat(),
                  wall_seconds=time.monotonic()-start,stop_reason=reason,
                  uart_sha256=hashlib.sha256(bytes(uart)).hexdigest())
    if transport_errno is not None:
        result['transport_errno']=transport_errno
    if a.input_plan:
        result.update(input_plan_sha256=hashlib.sha256(a.input_plan.read_bytes()).hexdigest(),planned_transmissions=len(plan),sent_transmissions=plan_index)
    if reason!='mcu_target':result['valid']=False;result['errors'].append(reason)
    save_result(a.out/'S2.result.json',result)
    if a.wake_file and a.wake_file.exists():
        request=urllib.request.Request(a.wake_file.read_text().strip(),
            data=json.dumps({'event':'collector_done','out':str(a.out),'valid':result['valid']}).encode(),
            headers={'Content-Type':'application/json','User-Agent':'LaneLedger-lab3-collector/1.0'},method='POST')
        try:
            with urllib.request.urlopen(request,timeout=20) as response:
                response.read()
                (a.out/'wake-delivery.json').write_text(json.dumps({'status':response.status,'utc':datetime.now(timezone.utc).isoformat()})+'\n')
        except Exception as e:(a.out/'wake-error.txt').write_text(type(e).__name__)
    print(json.dumps({'valid':result['valid'],'mcu_elapsed_ms':result['mcu_elapsed_ms'],'out':str(a.out)}),flush=True)
if __name__=='__main__':main()
