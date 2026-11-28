"""Exercise the compiled USART ISR and console parser without a probe or serial port."""
import argparse,json,struct,sys
from pathlib import Path

def check(binary,symbols):
    from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_MODE_MCLASS,UC_HOOK_CODE,UC_HOOK_MEM_WRITE
    from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_PC,UC_ARM_REG_SP,UC_ARM_REG_LR
    uc=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
    for address,size in [(0x08000000,0x10000),(0x20000000,0x20000),(0x40000000,0x30000)]:uc.mem_map(address,size)
    uc.mem_write(0x08000000,binary)
    start=symbols['_sidata']-0x08000000
    uc.mem_write(symbols['_sdata'],binary[start:start+symbols['_edata']-symbols['_sdata']])
    put=lambda a,v:uc.mem_write(a,struct.pack('<I',v))
    get=lambda a:struct.unpack('<I',uc.mem_read(a,4))[0]
    callback=0x0800e000;sentinel=0x0800f000;ops=[]
    def code(machine,address,size,user):
        if address==callback:
            ops.append(get(machine.reg_read(UC_ARM_REG_R0)))
            machine.reg_write(UC_ARM_REG_PC,machine.reg_read(UC_ARM_REG_LR))
    def write(machine,access,address,size,value,user):
        assert address<0x40000000,f'Console touched peripheral {address:#x}'
    uc.hook_add(UC_HOOK_CODE,code);uc.hook_add(UC_HOOK_MEM_WRITE,write)
    def call(name,r0=0,r1=0):
        uc.reg_write(UC_ARM_REG_SP,0x2001f000);uc.reg_write(UC_ARM_REG_LR,sentinel|1)
        uc.reg_write(UC_ARM_REG_R0,r0);uc.reg_write(UC_ARM_REG_R1,r1)
        uc.emu_start(symbols[name]|1,sentinel,count=30000)
        assert uc.reg_read(UC_ARM_REG_PC)==sentinel,name
    def rx(byte,status=0x20):
        put(0x40004400,status);put(0x40004404,byte);call('USART2_IRQHandler')
    def poll():call('bench_console_poll',callback|1,0)
    for b in b'HELP\n':rx(b)
    poll();assert ops==[0]
    rx(ord('S'));rx(ord('T'),0x28);poll()
    for b in b'ART\n':rx(b)
    poll();assert ops==[0] and get(symbols['g_console_rx_errors'])==1
    for b in b'START\n':rx(b)
    poll();assert ops==[0,3]
    for _ in range(600):rx(ord('X'))
    rx(3);poll();assert ops[-1]==4
    assert get(symbols['g_console_rx_errors'])>1
    print('PASS compiled USART2: valid RX, UART-error rejection, no fragment START, overflow/Ctrl-C priority; no GPIO/PWM/fault-register writes')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('binary',type=Path);p.add_argument('symbols',type=Path);p.add_argument('--deps',type=Path)
    a=p.parse_args()
    if a.deps:sys.path.insert(0,str(a.deps.resolve()))
    check(a.binary.read_bytes(),json.loads(a.symbols.read_text()))
