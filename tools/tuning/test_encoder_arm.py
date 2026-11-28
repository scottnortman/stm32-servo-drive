"""Execute the exact encoder Thumb image against a minimal TIM2 MMIO model."""
import argparse
import json
import struct
import sys
from pathlib import Path


def check(binary, symbols):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
    from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0

    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    for address, size in ((0x08000000, 0x10000), (0x20000000, 0x20000),
                          (0x40000000, 0x30000), (0xe0001000, 0x1000)):
        cpu.mem_map(address, size)
    cpu.mem_write(0x08000000, binary)

    def put(address, value):
        cpu.mem_write(address, struct.pack('<I', value & 0xffffffff))

    def get(address):
        return struct.unpack('<I', cpu.mem_read(address, 4))[0]

    timer, gpio_a, gpio_b = 0x40000000, 0x40020000, 0x40020400
    sr, cnt, ccr3 = timer + 0x10, timer + 0x24, timer + 0x3c
    capture, overcapture = 1 << 3, 1 << 11
    pending, instructions = 0, 0
    writes = set()

    def read(machine, access, address, size, value, user):
        nonlocal pending
        if address == sr:
            put(sr, pending)
        if address == ccr3:
            pending &= ~capture

    def write(machine, access, address, size, value, user):
        nonlocal pending
        if address >= 0x40000000:
            writes.add(address)
        if address == sr:
            pending &= value

    def instruction(machine, address, size, user):
        nonlocal instructions
        instructions += 1

    cpu.hook_add(UC_HOOK_MEM_READ, read)
    cpu.hook_add(UC_HOOK_MEM_WRITE, write)
    cpu.hook_add(UC_HOOK_CODE, instruction)

    def call(name, argument=0):
        nonlocal instructions
        instructions = 0
        cpu.reg_write(UC_ARM_REG_SP, 0x2001f000)
        cpu.reg_write(UC_ARM_REG_LR, 0x0800f001)
        cpu.reg_write(UC_ARM_REG_R0, argument)
        cpu.emu_start(symbols[name] | 1, 0x0800f000, count=5000)
        assert instructions < 5000, f'{name} failed to return'
        return instructions

    seed = 0xa5a55a5a
    for address in (gpio_a, gpio_b):
        for offset in (0, 0x0c, 0x20, 0x24):
            put(address + offset, seed)
    call('repo_encoder_feedback_init')
    for address, mask, configured in ((gpio_a, 0xf, 0xa), (gpio_a + 0x0c, 0xf, 0),
                                      (gpio_a + 0x20, 0xff, 0x11), (gpio_b, 3 << 20, 2 << 20),
                                      (gpio_b + 0x0c, 3 << 20, 0), (gpio_b + 0x24, 15 << 8, 1 << 8)):
        assert get(address) == (seed & ~mask | configured), hex(address)
    assert writes <= {gpio_a, gpio_a + 0x0c, gpio_a + 0x20,
                      gpio_b, gpio_b + 0x0c, gpio_b + 0x24, 0x40023830, 0x40023840,
                      *(timer + offset for offset in range(0, 0x30, 4))}, writes
    assert [get(timer + offset) for offset in (0, 8, 12, 24, 28, 32, 40, 44)] == [1, 3, 0, 0x9191, 0x91, 0x100, 0, 0xffffffff]
    writes.clear()

    def sample(ms, elapsed_us, count, index=None, lost=False):
        nonlocal pending
        put(symbols['epoch_us'], elapsed_us & 0xffff0000)
        put(0x40000824, elapsed_us & 0xffff)
        put(cnt, count)
        if index is not None:
            put(ccr3, index)
            pending |= capture
        if lost:
            pending |= overcapture
        return call('repo_encoder_feedback_poll', ms)

    def value(name):
        return get(symbols['g_encoder_' + name])

    # Start near rollover and model exact index counts at each full turn.
    first = sample(0, 0xfffffc18, 0xffffff00, 0xffffff00)
    assert value('index_events') == 1 and value('index_delta') == 0
    sample(0, 0xfffffc18, 5000)
    assert value('samples') == 1 and value('count') == 0xffffff00
    idle = sample(1, 0, 0xffffff10)
    assert value('samples') == 2 and value('max_gap_us') == 1000
    indexed = sample(1001, 1000000, 4745, 4744)
    assert value('count') == 4745 and value('index_position') == 4744 and value('index_delta') == 5000
    sample(2001, 2000000, 0xfffffeff, 0xffffff00)
    assert value('index_delta') == (-5000 & 0xffffffff) and value('index_events') == 3
    pending |= 1  # Unrelated TIM2 update flag, preserved by overcapture acknowledgement.
    overrun = sample(2002, 2001000, 0, 0, lost=True)
    assert value('index_overruns') == 1 and value('index_delta') == 0 and pending == 1
    sample(2003, 2002000, 1)
    assert value('index_overruns') == 1 and value('index_events') == 4 and pending == 1
    assert writes == {sr}, writes
    assert max(first, idle, indexed, overrun) < 300, 'Unexpected acquisition instruction growth'
    print(f'PASS: exact Thumb GPIO isolation, x4 TIM2 and CH3 setup, signed index spacing across wrap, timestamp wrap, overcapture and bounded polling ({max(first, idle, indexed, overrun)} modeled instructions max)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('symbols', type=Path)
    parser.add_argument('--deps', type=Path)
    args = parser.parse_args()
    if args.deps:
        sys.path.insert(0, str(args.deps.resolve()))
    check(args.binary.read_bytes(), json.loads(args.symbols.read_text()))
