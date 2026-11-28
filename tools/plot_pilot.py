"""Render a labelled excerpt of the project's measured VCD, without inventing edges."""
from pathlib import Path
import json
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

root=Path(__file__).resolve().parents[1]
capture=root/'docs/captures/lab3/pilot-83139f4ede5c48e1.vcd'
clock=json.loads(capture.with_suffix('.clock.json').read_text())
event=clock['contact_to_reaction_vcd'][0]
left=event['contact_ns']-8_000_000;right=event['reaction_ns']+5_000_000
channels={'CONTACT':[],'REACTION':[]};names={};time=0
for line in capture.open():
    if line.startswith('$var'):
        p=line.split();names[p[3]]=p[4]
    elif line.startswith('#'):time=int(line[1:])
    elif line[:1] in ('0','1') and line[1:].strip() in names:
        name=names[line[1:].strip()]
        if name in channels:channels[name].append((time,int(line[0])))
plt.rcParams.update({'font.size':12,'font.family':'DejaVu Sans','axes.spines.top':False,'axes.spines.right':False})
fig,axes=plt.subplots(2,1,figsize=(7.0,3.9),sharex=True,layout='constrained')
for ax,name,label,color in zip(axes,channels,['Контакт PA1\nLOW = OPEN','Реакція PB1\nHIGH = OPEN'],['#165a98','#a23919']):
    all_edges=channels[name];before=[x for x in all_edges if x[0]<=left]
    selected=[(left,before[-1][1] if before else 0)]+[x for x in all_edges if left<x[0]<right]
    selected.append((right,selected[-1][1]))
    ax.step([(t-left)/1e6 for t,v in selected],[v for t,v in selected],where='post',color=color,linewidth=1.1)
    ax.set_yticks([0,1]);ax.set_ylim(-.3,1.5);ax.set_ylabel(label,rotation=0,ha='right',va='center');ax.grid(axis='x',alpha=.18)
    for t in (event['contact_ns'],event['reaction_ns']):ax.axvline((t-left)/1e6,color='#555555',linestyle=':',linewidth=.8)
x0=(event['contact_ns']-left)/1e6;x1=(event['reaction_ns']-left)/1e6
axes[0].annotate('',xy=(x1,1.23),xytext=(x0,1.23),arrowprops={'arrowstyle':'<->','color':'#222222'})
axes[0].text((x0+x1)/2,1.32,'40,0817 мс',ha='center',fontsize=12)
axes[1].set_xlabel('Час від початку фрагмента, мс')
axes[0].set_title('Власний Wokwi VCD, подія OPEN seq=1',loc='left',fontsize=12,fontweight='bold')
out=root/'docs/captures/lab3/pilot-contact-annotated'
fig.savefig(out.with_suffix('.png'),dpi=180);fig.savefig(out.with_suffix('.pdf'))
print(out.with_suffix('.pdf'))
