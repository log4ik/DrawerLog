"""Prepare scenarios only. JSON is valid YAML; no simulation is launched."""
from pathlib import Path
import json
import random
target = Path(__file__).resolve().parents[1] / 'tests/scenarios'
target.mkdir(exist_ok=True)
def control(part,name,value): return {'set-control':{'part-id':part,'name':name,'value':value}}
def send(text): return {'write-serial':text}
def delay(ms): return {'delay':f'{ms}ms'}
def save(name,steps):
    (target/(name+'.yaml')).write_text(json.dumps({'name':'DrawerLog '+name,'version':1,
        'author':'Логовський Роман Ігорович','steps':steps},ensure_ascii=False,indent=2)+'\n')
ready=[{'wait-serial':'SELFTEST contact=OK adc=OK mpu=OK'}]
save('S1',ready+[delay(210000),send('s'),delay(3000)])
steps=list(ready)
for minute in range(61):
    steps += [control('contact','pressed',1),delay(200),control('contact','pressed',0),delay(800)]
    if minute%5==0: steps += [send('d')]
    steps += [delay(59000)]
save('S2-hour',steps+[send('s'),delay(3000)])
steps=list(ready)
for _ in range(16):
    steps += [control('contact','pressed',1),delay(150),control('contact','pressed',0),delay(150)]
rng=random.Random(35)
for _ in range(35):
    steps += [send('d'+'h'*128),delay(rng.randint(1,23)),control('contact','pressed',1),
              delay(170),control('contact','pressed',0),delay(230)]
save('S3',steps+[delay(210000),send('s'),delay(4000)])
save('fault-recovery',ready+[control('fault','pressed',1),delay(2500),
     control('contact','pressed',1),delay(200),control('contact','pressed',0),
     control('fault','pressed',0),delay(3500),send('s'),delay(3000)])
save('boot-not-ready',[control('fault','pressed',1),delay(2500),
     control('fault','pressed',0),delay(3500),send('s'),delay(3000)])
steps=list(ready)
for n in [1,4,16,64,256,1024]: steps += [send('h'*n),delay(4000),send('s'),delay(3000)]
save('uart-boundary',steps)
save('independent-inputs',ready+[control('ldr','lux',0),control('contact','pressed',1),delay(500),
     control('contact','pressed',0),delay(500),control('ldr','lux',1000),delay(500),
     control('imu','accelX',2),delay(500),control('imu','accelX',0),delay(800),send('d'),delay(3000),send('s'),delay(3000)])
print('Prepared 7 scenarios; not run. S2 lasts 3660 seconds plus startup/statistics.')
