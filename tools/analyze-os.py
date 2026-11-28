#!/usr/bin/env python3
"""Analyze the owner's second native capture; never infer sub-ms timing from HAL ms."""
import argparse,json,re,importlib.util,statistics
from array import array
from pathlib import Path
from bisect import bisect_right
p=argparse.ArgumentParser();p.add_argument('run',type=Path);a=p.parse_args();root=a.run
spec=importlib.util.spec_from_file_location('legacy',Path(__file__).with_name('analyze-lab3.py'))
legacy=importlib.util.module_from_spec(spec);spec.loader.exec_module(legacy)
rows={f'D{i}':(array('Q'),bytearray()) for i in range(8)};names={};t=end=0
stand=json.loads((root/'stand.json').read_text())
capture=root/('capture.vcd' if stand.get('channel_mode')=='os-primary' else 'capture-os.vcd')
with capture.open() as f:
    for line in f:
        line=line.strip()
        if line.startswith('$timescale') and '1ns' not in line:raise ValueError('Expected1ns')
        if line.startswith('$var wire'):
            _,_,_,code,name,*_=line.split();names[code]=name
        elif line.startswith('#'):t=end=int(line[1:])
        elif line[:1] in ['0','1'] and line[1:] in names:
            name=names[line[1:]]
            if name not in rows:continue
            times,values=rows[name];v=int(line[0]);idle=1 if name=='D7' else 0
            if (values[-1] if values else idle)!=v:times.append(t);values.append(v)
lines=list(legacy.uart_lines(legacy.uart(rows['D7'])))
(root/'os-vcd-uart.log').write_text('\n'.join(line for _,_,line in lines)+'\n')
stand=json.loads((root/'stand.json').read_text());diag=stand.get('isolated_diagnostic',stand.get('diag',0))
start=0;stop=end
if diag:
    boots=[t for t,_,line in lines if line.startswith('BOOT ')]
    terminal=[e for _,e,line in lines if line.startswith(('DIAG done ','FATAL '))]
    if boots:start=boots[0]
    if terminal:stop=min(terminal)
else:
    # STATUS stamps are evaluated immediately before printf, independent of the host.
    offsets=[]
    for t,_,line in lines:
        m=re.match(r'STATUS t_ms=(\d+)',line)
        if m:offsets.append(t-int(m[1])*1000000)
    result=json.loads((root/'S2.result.json').read_text())
    if offsets:
        offset=statistics.median(offsets)
        start=max(0,int(result['first_mcu_ms']*1000000+offset))
        stop=min(end,int(result['last_mcu_ms']*1000000+offset))
ticks=[(s,e) for s,e in legacy.pulses(rows['D0']) if start<=s<e<=stop]
tick_ns=sum(e-s for s,e in ticks)
metrics={'tick_pulse_us':legacy.summarize([(e-s)/1000 for s,e in ticks]),
    'tick_period_us':legacy.summarize([(b[0]-a[0])/1000 for a,b in zip(ticks,ticks[1:])]),
    'tick_window_share_pct':tick_ns*100/(stop-start) if stop>start else None}
markers=[(s,e) for s,e in legacy.pulses(rows['D3']) if start<=s<e<=stop]
metrics['marker_pulse_us']=legacy.summarize([(e-s)/1000 for s,e in markers])
shares={}
if not diag:
    transitions=sorted({start,stop}|{t for name in ['D1','D2'] for t in rows[name][0] if start<t<stop})
    shares={str(i):0 for i in range(4)}
    for s,e in zip(transitions,transitions[1:]):
        tag=legacy.state(rows['D1'],s,0)+2*legacy.state(rows['D2'],s,0)
        shares[str(tag)]+=e-s
    shares={stand['task_tags'][k]:{'time_ns':v,'share_pct':v*100/(stop-start)} for k,v in shares.items()}
    # Retain one trace window during export. Tag changes directly show preemption.
    trace=[]
    for t in transitions:
        if 280e9<=t<=281e9:
            trace.append({'vcd_ns':t,'tag':legacy.state(rows['D1'],t,0)+2*legacy.state(rows['D2'],t,0)})
else:trace=[]
out={'window_ns':[start,stop],'capture_end_ns':end,'metrics':metrics,'task_tag_shares':shares,
    'trace_export_280_281s':trace,'decoded_terminal':[s for _,_,s in lines if s.startswith(('DIAG done ','FATAL '))],
    'limits':['Native1ns event timestamps are simulator events, not physical sampling accuracy.',
        'PB5 covers the kernel tick call, excludes our wrapper, HAL tick and outer exception entry/exit.',
        'Task tags charge IRQ and scheduler work to the interrupted/current tag; they are not pure useful CPU time.',
        'Tick share overlaps task-tag shares and must not be added to them.',
        'HAL-ms runtime may quantize short intervals to zero; marker pulse/VCD is the fine method.']}
(root/'OS.analysis.json').write_text(json.dumps(out,indent=2)+'\n')
print(json.dumps({'run':str(root),'window_ns':[start,stop],'metrics':metrics,'task_tag_shares':shares},indent=2))
