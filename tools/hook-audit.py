#!/usr/bin/env python3
import argparse,json,re,sys
from pathlib import Path
def audit(a):
 e=[]; root=Path(a.root); port=Path(a.port) if a.port else root/'build/port'; files=list(root.glob('src/platform/z63_c201/*.S'))+[port/'z63_port.S']; text=chr(10).join(p.read_text(errors='replace') for p in files if p.exists())
 if 'z63_gyro_evr_gate' in text or '41025464' in text:e.append('gyro e-VR hook is installed before admission')
 if (port/'build.json').exists():
  b=json.loads((port/'build.json').read_text())
  if b.get('routes') is not None and b['routes']<1:e.append('empty route table')
  if b.get('port_rx_bytes',0)%4:e.append('RX image is not instruction aligned')
 s=(port/'z63_port.S').read_text(errors='replace') if (port/'z63_port.S').exists() else ''
 if s and s.count('ldp x16,x17,[sp],#16') < s.count('stp x16,x17,[sp,#-16]!'):e.append('veneer push/pop mismatch')
 if e: print(*(('ERROR '+x) for x in e),sep=chr(10),file=sys.stderr); return 1
 print('hook-audit: PASS'); return 0
if __name__=='__main__':
 p=argparse.ArgumentParser();p.add_argument('--root',default=Path(__file__).parents[1]);p.add_argument('--port');p.add_argument('--firmware');p.add_argument('--preimage');p.add_argument('--base',default='0x40000000');raise SystemExit(audit(p.parse_args()))
