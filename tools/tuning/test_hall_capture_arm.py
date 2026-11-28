"""Exercise actual Cortex-M capture code and MMIO isolation without hardware.

Models SR-read/CCR-read capture flag clearing and write-zero SR semantics.
Checks captures on either side of overflow, overflow-only races, overruns,
and PB1/EXTI/drive isolation. Requires Unicorn; never touches a probe.
"""
import argparse
import json
import struct
import sys
from pathlib import Path


def check(binary, symbols, noise_rejection=False):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
    from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
    from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    for address, size in [(0x08000000, 0x10000), (0x20000000, 0x20000),
                          (0x40000000, 0x30000), (0xE000E000, 0x2000), (0xE0001000, 0x1000)]:
        uc.mem_map(address, size)
    uc.mem_write(0x08000000, binary)
    # Initialize ELF data from BIN using linker load/run symbols.
    if all(n in symbols for n in ('_sidata', '_sdata', '_edata')):
        offset = symbols['_sidata'] - 0x08000000
        uc.mem_write(symbols['_sdata'], binary[offset:offset + symbols['_edata'] - symbols['_sdata']])
    put = lambda a, v: uc.mem_write(a, struct.pack('<I', v & 0xffffffff))
    get = lambda a: struct.unpack('<I', uc.mem_read(a, 4))[0]
    sr, ccr, cnt = 0x40000810, 0x40000834, 0x40000824
    status = [0]
    ccr_reads = [0]
    allowed = [False]

    def read(machine, access, address, size, value, user):
        if address == sr:
            put(sr, status[0])
        elif address == ccr:
            ccr_reads[0] += 1
            status[0] &= ~2  # SR->CCR read acknowledges CC1IF.

    def write(machine, access, address, size, value, user):
        if allowed[0] and address >= 0x40000000:
            assert address == sr, f'Capture touched unrelated peripheral {address:#x}'
        if address == sr:
            status[0] &= value

    uc.hook_add(UC_HOOK_MEM_READ, read)
    uc.hook_add(UC_HOOK_MEM_WRITE, write)

    def call(name):
        uc.reg_write(UC_ARM_REG_SP, 0x2001f000)
        uc.reg_write(UC_ARM_REG_LR, 0x0800f001)
        uc.emu_start(symbols[name] | 1, 0x0800f000, count=10000)

    def pins(code):
        put(0x40020410, ((code >> 2) & 1) << 6 | ((code >> 1) & 1) << 7 | (code & 1) << 8 | 2)

    qualified='hall_capture_stm32_qualified' in symbols
    for seed in [0, 0xffffffff, 0x5a5aa5a5]:
        put(0x40020400, seed); put(0x4002040c, seed)
        put(0x40020420, seed); put(0x40020424, seed)
        pins(6);call('hall_capture_stm32_init')
        assert get(0x40020400) == (seed & ~0x3f000 | (0 if qualified else 0x2a000))
        assert get(0x4002040c) == (seed & ~0x3f000 | 0x15000)
        assert get(0x40020420) == (seed if qualified else seed & ~0xff000000 | 0x22000000)
        assert get(0x40020424) == (seed if qualified else seed & ~15 | 2)
        call('hall_capture_stm32_config_ok');assert uc.reg_read(UC_ARM_REG_R0) == 1
    allowed[0] = True
    if noise_rejection:
        # A filtered capture may be pending after GPIO has returned to its
        # original level. This must not poison a qualified measurement source.
        pins(6);put(ccr,1000);status[0]=2;call('TIM4_IRQHandler')
        assert get(symbols['g_hall_capture_errors'])==0, 'Short pulse / late GPIO read poisoned Hall feedback'
        print('PASS: raw capture without qualified state change cannot poison feedback')
        return
    if qualified:
        for _ in range(3):call('repo_tune_hall_tick')
        assert get(symbols['g_hall_capture_errors'])==0
        # Pulse shorter than the existing three-sample qualification.
        pins(4);call('repo_tune_hall_tick');pins(6)
        for _ in range(3):call('repo_tune_hall_tick')
        assert get(symbols['g_hall_capture_edges'])==0
        for code,epoch,count in [(4,65536,17797),(5,131072,35594),(1,196608,53391)]:
            put(symbols['epoch_us'],epoch);put(cnt,count);status[0]=0;pins(code)
            for _ in range(3):call('repo_tune_hall_tick')
        assert get(symbols['g_hall_capture_edges'])==3 and get(symbols['g_hall_capture_errors'])==0
        assert get(symbols['hall']+8)==249999
        # Clock callback includes a pending overflow, independently of edge ISR.
        put(symbols['epoch_us'],0xffff0000);put(cnt,0x10);status[0]=1
        call('now_us');assert uc.reg_read(UC_ARM_REG_R0)==0x10
        call('TIM4_IRQHandler');assert get(symbols['epoch_us'])==0
        print('PASS compiled qualifier: rejected short pulse, three stable states published, coherent microsecond clock through wrap; PB1/EXTI/drive untouched')
        return
    # 83.333 ms at 30 RPM crosses overflow between consecutive Hall edges.
    status[0] = 1;call('TIM4_IRQHandler')
    pins(4);put(ccr, 83333 - 65536);status[0] = 2;call('TIM4_IRQHandler')
    mailbox = symbols['hall']  # HallFeedback starts with PositionMailbox.
    assert get(mailbox + 8) == 83333 and get(mailbox + 4) == 1
    # Capture before overflow serviced together: use the old epoch.
    pins(5);put(ccr, 0xfff0);status[0] = 3;call('TIM4_IRQHandler')
    assert get(mailbox + 8) == 0x1fff0 and get(mailbox + 4) == 2
    # Capture after overflow serviced together: add the pending epoch.
    pins(1);put(ccr, 0x10);status[0] = 3;call('TIM4_IRQHandler')
    assert get(mailbox + 8) == 0x30010 and get(mailbox + 4) == 3
    old_reads = ccr_reads[0]
    status[0] = 1;call('TIM4_IRQHandler')
    assert ccr_reads[0] == old_reads, 'Overflow-only IRQ must not consume a new capture'
    pins(3);put(ccr, 0x20);status[0] = 2 | 0x200;call('TIM4_IRQHandler')
    assert get(symbols['g_hall_capture_errors']) == 1
    assert get(mailbox + 12) & 4, 'Overcapture must invalidate the source'
    print('PASS compiled TIM4: AF2/pulls isolated to PB6/7/8; PB1/EXTI/drive untouched; 1MHz filtered XOR capture, overflow ordering, overflow-only race, overcapture invalidation')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path);parser.add_argument('symbols', type=Path)
    parser.add_argument('--deps', type=Path)
    parser.add_argument('--noise-rejection', action='store_true')
    args = parser.parse_args()
    if args.deps: sys.path.insert(0, str(args.deps.resolve()))
    check(args.binary.read_bytes(), json.loads(args.symbols.read_text()),args.noise_rejection)
