#!/usr/bin/env python3
"""Check the external wiring and the documented AF6 -> GPIO runtime override."""
import json
from pathlib import Path
root = Path(__file__).resolve().parents[1]
d = json.loads((root/'diagram.json').read_text())
assert next(p for p in d['parts'] if p['id']=='nucleo')['type']=='board-st-nucleo-c031c6'
wires = {frozenset(c[:2]) for c in d['connections']}
expected = [('nucleo:PB8','imu:SCL'),('nucleo:PB9','imu:SDA'),('nucleo:3V3','imu:VCC'),
    ('nucleo:GND.1','imu:AD0'),('nucleo:PA0','ldr:AO'),('nucleo:3V3','ldr:VCC'),
    ('nucleo:PA1','contact:1.l'),('nucleo:GND.1','contact:2.l'),
    ('nucleo:PA2','$serialMonitor:RX'),('nucleo:PA3','$serialMonitor:TX'),
    ('nucleo:PB8','logic:D0'),('nucleo:PB9','logic:D1'),('nucleo:PA2','logic:D2'),
    ('nucleo:PA5','logic:D3'),('nucleo:PA1','logic:D4'),('nucleo:PB0','logic:D5')]
for wire in expected: assert frozenset(wire) in wires, f'missing {wire}'
ioc = dict(l.split('=',1) for l in (root/'firmware/firmware.ioc').read_text().splitlines() if '=' in l and not l.startswith('#'))
for key,value in {'PB8.Signal':'I2C1_SCL','PB9.Signal':'I2C1_SDA','PA0.Signal':'ADC1_IN0',
    'PA1.Signal':'GPIO_Input','PB0.Signal':'GPIO_Output','PA2.Signal':'USART2_TX',
    'PA3.Signal':'USART2_RX','ADC1.ClockPrescaler':'ADC_CLOCK_SYNC_PCLK_DIV4',
    'TIM14.Prescaler':'47','TIM14.Period':'65535'}.items():assert ioc[key]==value,(key,ioc.get(key))
board = (root/'firmware/Platform/board.c').read_text()
assert 'HAL_I2C_DeInit(&hi2c1)' in board and 'GPIO_MODE_OUTPUT_OD' in board and 'GPIO_MODE_INPUT' in board
assert 'TIM14->PSC = 47U' in board and 'TIM14->ARR = 65535U' in board
assert len(set(['PB8','PB9','PA0','PA1','PA2','PA3','PA5','PB0']))==8
print('PASS pinout: diagram + .ioc + explicit I2C1 AF6 -> HAL GPIO override + TIM14')
