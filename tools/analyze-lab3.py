#!/usr/bin/env python3
"""LaneLedger raw VCD + UART analysis. Every figure derives from this run."""
import argparse,json,re,statistics,hashlib
from pathlib import Path
from array import array
from bisect import bisect_right

NAMES=['tx','rx','trig_a','echo_a','trig_b','echo_b','zone','export']
def summarize(values):
    if not values:return {'n':0}
    a=sorted(values)
    return {'n':len(a),'min':a[0],'avg':statistics.mean(a),'max':a[-1],
            'p99':a[min(len(a)-1,int(len(a)*0.99))]}
def read_vcd(path):
    nets={};rows={n:(array('Q'),bytearray()) for n in NAMES};t=0;end=0
    with path.open() as f:
        for line in f:
            line=line.strip()
            if line.startswith('$timescale') and '1ns' not in line:raise ValueError('expected1ns VCD')
            if line.startswith('$var wire'):
                _,_,_,code,name,*_=line.split();nets[code]=NAMES[int(name[1:])]
            elif line.startswith('#'):t=int(line[1:]);end=t
            elif line[:1] in ['0','1'] and line[1:] in nets:
                name=nets[line[1:]];a,v=rows[name];value=int(line[0]);idle=1 if name in ['tx','rx'] else 0
                if (v[-1] if v else idle)!=value:a.append(t);v.append(value)
    return rows,end
def state(rows,t,idle):
    a,v=rows;i=bisect_right(a,t)-1;return v[i] if i>=0 else idle
def pulses(rows):
    high=None
    for t,v in zip(*rows):
        if v:high=t
        elif high is not None:
            if t>high:yield high,t
            high=None
def uart(rows):
    bit=1e9/115200;after=0;out=[]
    for t,v in zip(*rows):
        if v or t<after or not state(rows,t+9.5*bit,1):continue
        byte=sum(state(rows,t+(1.5+i)*bit,1)<<i for i in range(8))
        out.append((t,byte));after=t+9.75*bit
    return out
def uart_lines(data):
    text=bytearray();first=last=0
    for t,b in data:
        if not text:first=t
        text.append(b);last=t
        if b==10:
            yield first,last,text.decode('ascii',errors='replace').strip();text.clear()
def main():
    p=argparse.ArgumentParser();p.add_argument('run',type=Path);p.add_argument('--plot',action='store_true');a=p.parse_args();root=a.run
    rows,end=read_vcd(root/'capture.vcd');capture_end=end
    saved=json.loads((root/'S2.result.json').read_text())
    full_lines=list(uart_lines(uart(rows['tx'])))
    # The collector stops on a complete MCU-stamped line. Exclude GUI Stop tail.
    terminal=[]
    for start,line_end,line in full_lines:
        m=re.match(r'(?:BMP|STATUS|MEM) t_ms=(\d+)',line)
        if m and int(m[1])==saved.get('last_mcu_ms'):terminal.append(int(line_end+10e9/115200))
    if terminal:
        end=min(capture_end,max(terminal))
        for name,(times,values) in rows.items():
            n=bisect_right(times,end);rows[name]=(times[:n],values[:n])
    tx=uart(rows['tx']);rx=uart(rows['rx']);txlines=list(uart_lines(tx));rxlines=list(uart_lines(rx))
    (root/'vcd-uart.log').write_text('\n'.join(s for _,_,s in txlines)+'\n')
    (root/'vcd-input.log').write_text('\n'.join(f'{t/1e9:.9f} {s}' for t,_,s in rxlines)+'\n')
    metrics={}
    for side in ['a','b']:
        tr=list(pulses(rows['trig_'+side]));echo=list(pulses(rows['echo_'+side]))
        metrics['trig_'+side+'_width_us']=summarize([(e-s)/1e3 for s,e in tr])
        metrics['echo_'+side+'_width_us']=summarize([(e-s)/1e3 for s,e in echo])
        metrics['trig_'+side+'_period_us']=summarize([(tr[i+1][0]-tr[i][0])/1e3 for i in range(len(tr)-1)])
    triggers=sorted(t for n in ['trig_a','trig_b'] for t,_ in pulses(rows[n]))
    metrics['alternating_period_us']=summarize([(b-a)/1e3 for a,b in zip(triggers,triggers[1:])])
    saved=json.loads((root/'S2.result.json').read_text())
    reported=saved.get('periods',{}).get('ping',{})
    n=reported.get('n',0);aligned=triggers[:n+1]
    comparison={'MCU_period':reported,'VCD_same_releases_us':summarize([(b-a)/1e3 for a,b in zip(aligned,aligned[1:])])}
    exports=list(pulses(rows['export']));metrics['export_duration_us']=summarize([(e-s)/1e3 for s,e in exports])
    export_wire=[]
    txtimes=[t for t,_ in tx]
    for s,e in exports:
        n=bisect_right(txtimes,e)-bisect_right(txtimes,s)
        theoretical=n*10e6/115200
        export_wire.append({'start_ns':s,'end_ns':e,'bytes':n,'duration_us':(e-s)/1e3,
                            'theory_us':theoretical,'overhead_pct':((e-s)/1e3/theoretical-1)*100 if theoretical else None})
    zones=[]
    for t,_,line in txlines:
        m=re.search(r'^ZONE t_us=(\d+) side=([AB]) state=(\w+)',line)
        if m:zones.append({'uart_vcd_ns':t,'mcu_us':int(m[1]),'side':m[2],'state':m[3]})
    marks=list(rows['zone'][0]);paired=[]
    stand=json.loads((root/'stand.json').read_text()) if (root/'stand.json').exists() else {}
    rtos=stand.get('lab') in (4,5)
    offset=statistics.median([mark-z['mcu_us']*1000 for mark,z in zip(marks[:20],zones[:20])]) if rtos and zones and marks else 0
    # QP logs every PA4 transition in order. On long captures the two clocks
    # drift. Use that bijection only if both time scales independently agree
    # to much less than half the shortest interval and every mark precedes TX.
    ordinal=False
    aligned_marks=marks[:len(zones)]
    remaining_marks=marks[len(zones):]
    # A last producer edge can precede the capture boundary while its UART
    # message is still pending. Accept only an unlabelled suffix strictly
    # later than all decoded zone transmissions. Never guess an interior gap.
    suffix_after_wire=zones and all(t>zones[-1]['uart_vcd_ns'] for t in remaining_marks)
    if stand.get('lab')==5 and len(aligned_marks)==len(zones)>1 and suffix_after_wire and zones[-1]['mcu_us']>zones[0]['mcu_us']:
        slope=(aligned_marks[-1]-aligned_marks[0])/(zones[-1]['mcu_us']-zones[0]['mcu_us'])
        intercept=aligned_marks[0]-slope*zones[0]['mcu_us']
        residual=max(abs(t-(slope*z['mcu_us']+intercept)) for t,z in zip(aligned_marks,zones))
        gap=min(b-a for a,b in zip(marks,marks[1:]))
        ordinal=residual<2e6 and residual*2<gap and all(t<=z['uart_vcd_ns'] for t,z in zip(aligned_marks,zones))
    for index,z in enumerate(zones):
        if ordinal:
            mark=marks[index]
        elif rtos:
            expected=z['mcu_us']*1000+offset
            i=bisect_right(marks,expected)
            candidates=marks[max(0,i-1):min(len(marks),i+1)]
            if not candidates:continue
            mark=min(candidates,key=lambda t:abs(t-expected))
            if abs(mark-expected)>2000000:continue
        else:
            i=bisect_right(marks,z['uart_vcd_ns'])-1
            if i<0:continue
            mark=marks[i]
        # Lab3 toggles before output; Lab4 carries the producer timestamp through its queue.
        paired.append({'gpio_vcd_ns':mark,**z,'gpio_minus_mcu_us':mark/1e3-z['mcu_us']})
    metrics['zone_gpio_vs_mcu_offset_us']=summarize([x['gpio_minus_mcu_us'] for x in paired])
    # Pair command newlines on RX to ACK first start bit on TX, by FIFO and text.
    stand=json.loads((root/'stand.json').read_text()) if (root/'stand.json').exists() else {}
    ack=[];cursor=0
    for _,newline,cmd in rxlines:
        if not cmd:continue
        # Dropped repeated status commands in the flood have no request IDs.
        # Keep MCU rx_us as authority; cross-check uniquely paired short traffic.
        if stand.get('mode') in [2,6] and cmd=='status':continue
        for i in range(cursor,len(txlines)):
            t,line_end,line=txlines[i]
            # A lost command must not consume an ACK from minutes later.
            # All non-flood command instances are at least four seconds apart;
            # retain unmatched requests separately rather than inventing latency.
            if newline<=t<newline+3000000000 and line.startswith('ACK ') and line.endswith('cmd='+cmd):
                stamp=re.search(r'latency_us=(\d+)',line)
                ack.append({'command':cmd,'rx_newline_start_ns':newline,'ack_start_ns':t,
                            'wire_reply_us':(t-(newline+10e9/115200))/1e3,
                            'wire_first_line_us':(line_end-newline)/1e3,
                            'mcu_reply_us':int(stamp[1]) if stamp else None})
                cursor=i+1;break
    metrics['reply_wire_us']=summarize([x['wire_reply_us'] for x in ack])
    metrics['reply_first_line_us']=summarize([x['wire_first_line_us'] for x in ack])
    metrics['reply_mcu_us']=summarize([x['mcu_reply_us'] for x in ack if x['mcu_reply_us'] is not None])
    metrics['reply_wire_minus_mcu_us']=summarize([x['wire_reply_us']-x['mcu_reply_us'] for x in ack if x['mcu_reply_us'] is not None])
    # For every scheduled distance transition, choose the first confirmed matching
    # zone marker. The test C timer's get_sim_nanos uses this same VCD clock.
    changes=[]
    if stand.get('mode') in [2,6]:
        for base,count in [(10000,60),(280000,35)]:
            for cycle in range(count):
                reverse=bool(cycle&1);order=['B','A'] if reverse else ['A','B'];start=base+cycle*4000
                for offset,side,st in [(400,order[0],'present'),(1000,order[1],'present'),(1600,order[0],'free'),(2200,order[1],'free')]:
                    t=(start+offset)*1000000
                    matched=next((z for z in paired if z['side']==side and z['state']==st and t<=z['gpio_vcd_ns']<t+1600000000),None)
                    if matched:changes.append({'input_ns':t,'side':side,'state':st,'response_ns':matched['gpio_vcd_ns'],'latency_ms':(matched['gpio_vcd_ns']-t)/1e6,'phase':'normal' if base==10000 else 'export'})
        for phase in ['normal','export']:
            metrics['zone_'+phase+'_reaction_ms']=summarize([x['latency_ms'] for x in changes if x['phase']==phase])
    out={'vcd_end_s':end/1e9,'capture_end_s':capture_end/1e9,'collector_window_clipped':bool(terminal),'metrics':metrics,'zone_pairs':paired,'validated_ordinal_zone_alignment':ordinal,'unlabelled_trailing_edges':len(remaining_marks) if ordinal else None,'command_pairs':ack,'distance_changes':changes,'export_wire':export_wire,'independent_period_comparison':comparison,
         'limits':['VCD1ns event quantization is not physical sampling resolution.','wire reply measures newline stop-bit end to ACK first start bit; MCU excludes formatting/TX first-byte overhead.','Zone reactions use fixed fixture timer events and PA4 toggles; do not establish acoustic delay.'],
         'tx_bytes':len(tx),'rx_bytes':len(rx),'tx_boots':sum(s.startswith('BOOT ') for _,_,s in txlines)}
    (root/'analysis.json').write_text(json.dumps(out,indent=2)+'\n')
    if a.plot:
        import matplotlib;matplotlib.use('Agg');import matplotlib.pyplot as plt
        # A measured export and the first zone response during it.
        if exports:
            s,e=next(((s,e) for s,e in exports if s>=280e9),exports[0]);lo=s-200e6;hi=e+700e6
            fig,ax=plt.subplots(figsize=(10.5,4))
            for index,name in enumerate(['trig_a','echo_a','trig_b','echo_b','zone','export']):
                times,values=rows[name];i=bisect_right(times,lo);j=bisect_right(times,hi)
                x=[lo]+list(times[i:j])+[hi];y=[state(rows[name],lo,0)]+list(values[i:j])+[state(rows[name],hi,0)]
                ax.step([(v-lo)/1e6 for v in x],[index+v*.65 for v in y],where='post',lw=1)
            ax.axvspan((s-lo)/1e6,(e-lo)/1e6,color='#bb4430',alpha=.12,label=f'export {(e-s)/1e6:.1f} ms')
            relevant=[x for x in changes if lo<=x['input_ns']<=hi and x['state']=='present']
            if relevant:
                x=relevant[0];ax.axvline((x['input_ns']-lo)/1e6,color='black',ls='--',lw=.8)
                ax.annotate(f"{x['side']}: {x['latency_ms']:.1f} ms",xy=((x['response_ns']-lo)/1e6,4.65),xytext=((x['input_ns']-lo)/1e6,6.2),arrowprops={'arrowstyle':'->'})
            ax.set_yticks(range(6),['TRIG A','ECHO A','TRIG B','ECHO B','ZONE PA4','EXPORT PA10']);ax.set_xlabel(f'Time from {lo/1e9:.6f} s, ms');ax.set_ylim(-.3,6.7);ax.grid(axis='x',alpha=.2);ax.legend(loc='upper right');fig.tight_layout();fig.savefig(root/'export-trace.png',dpi=180);plt.close(fig)
    print(json.dumps({'run':str(root),'end_s':out['vcd_end_s'],'tx_boots':out['tx_boots'],'metrics':metrics},indent=2))
if __name__=='__main__':main()
