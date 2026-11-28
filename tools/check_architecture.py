#!/usr/bin/env python3
"""Enforce the include direction on portable layers, including indirect headers."""
from pathlib import Path
import re
root = Path(__file__).resolve().parents[1]
allowed = {'App': {'drawer.h', 'archive.h', 'mpu6050.h', 'stdbool.h', 'stddef.h', 'stdint.h', 'string.h'},
           'Devices': {'mpu6050.h', 'stdbool.h', 'stddef.h', 'stdint.h', 'string.h'}}
for layer, headers in allowed.items():
    for file in (root / 'firmware' / layer).glob('*.[ch]'):
        includes = re.findall(r'^\s*#\s*include\s*[<"]([^>"]+)', file.read_text(), re.M)
        for header in includes:
            assert header in headers, f'{file}: forbidden dependency {header}'
print('PASS architecture: App -> device types; Devices -> bus contract; no HAL/Platform/Core includes')
