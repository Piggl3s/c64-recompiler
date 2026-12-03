#!/usr/bin/env python3
"""The 6510 CPU, described once and generated twice:

  src/m6502_interp.c  - cpu_step(): one instruction per call (the interpreter)
  src/d6502_interp.c  - drv_step(): the same, for the 1541 disk drive's 6502
  src/m6502_tables.c  - m6502_ops[256]: name, length, flow and a C template per
                        opcode, which the recompiler pastes into generated code
                        with the operand bytes filled in (@B1, @B2, @PC).

Each instruction is one C fragment that uses @B1/@B2 for its operand bytes and
@PC for its own address; the interpreter defines b1/b2 from memory, the
recompiler substitutes constants. Timing is in CPU cycles: the base count is
added first, plus a page-crossing cycle where the real chip takes one, then
the memory accesses happen (so an I/O access sees cyc-1, its last cycle).
All NMOS opcodes are implemented, including the undocumented ones games use.
"""
import os, sys

# mode: (length, effective-address C, page-cross penalty C or None)
EA = {
    'imp': (1, None, None),
    'acc': (1, None, None),
    'imm': (2, None, None),
    'zp':  (2, '(@B1)', None),
    'zpx': (2, '((@B1 + rX) & 0xFF)', None),
    'zpy': (2, '((@B1 + rY) & 0xFF)', None),
    'abs': (3, '(@B1 | (@B2 << 8))', None),
    'abx': (3, '((@B1 | (@B2 << 8)) + rX) & 0xFFFF', '((@B1 + rX) > 0xFF)'),
    'aby': (3, '((@B1 | (@B2 << 8)) + rY) & 0xFFFF', '((@B1 + rY) > 0xFF)'),
    'izx': (2, 'RD16ZP((@B1 + rX) & 0xFF)', None),
    'izy': (2, '(RD16ZP(@B1) + rY) & 0xFFFF', '(((RD16ZP(@B1) & 0xFF) + rY) > 0xFF)'),
    'ind': (3, None, None),
    'rel': (2, None, None),
}
ZPMODES = ('zp', 'zpx', 'zpy')

ops = {}   # opcode -> dict

def op(code, name, mode, cyc, body, flow='none', pagex=False, writes=False, ill=False):
    ops[code] = dict(name=name, mode=mode, cyc=cyc, body=body, flow=flow, pagex=pagex, writes=writes, ill=ill)

def NZ(v): return f'fN = fZ = {v};'

# ---- semantic bodies; M = operand value, WRITE(v) = store back ----
def load(reg): return lambda m: f'{reg} = {m}; {NZ(reg)}'
def store(expr): return ('store', expr)

ALU = {
    'ORA': lambda m: f'rA |= {m}; {NZ("rA")}',
    'AND': lambda m: f'rA &= {m}; {NZ("rA")}',
    'EOR': lambda m: f'rA ^= {m}; {NZ("rA")}',
    'ADC': lambda m: f'do_adc({m});',
    'SBC': lambda m: f'do_sbc({m});',
    'CMP': lambda m: f'do_cmp(rA, {m});',
    'CPX': lambda m: f'do_cmp(rX, {m});',
    'CPY': lambda m: f'do_cmp(rY, {m});',
    'LDA': load('rA'), 'LDX': load('rX'), 'LDY': load('rY'),
    'BIT': lambda m: f'{{ uint8_t _m = {m}; fN = _m; fV = _m & 0x40; fZ = rA & _m; }}',
    'LAX': lambda m: f'rA = rX = {m}; {NZ("rA")}',
    'LAS': lambda m: f'rA = rX = rS = ({m}) & rS; {NZ("rA")}',
    'NOP': lambda m: f'(void)({m});',
}
# read-modify-write: v is the byte, result written back
RMW = {
    'ASL': 'fC = v >> 7; v = (uint8_t)(v << 1); fN = fZ = v;',
    'LSR': 'fC = v & 1; v >>= 1; fN = fZ = v;',
    'ROL': '{ uint8_t c = fC; fC = v >> 7; v = (uint8_t)((v << 1) | c); fN = fZ = v; }',
    'ROR': '{ uint8_t c = fC; fC = v & 1; v = (uint8_t)((v >> 1) | (c << 7)); fN = fZ = v; }',
    'INC': 'v++; fN = fZ = v;',
    'DEC': 'v--; fN = fZ = v;',
    # undocumented combinations
    'SLO': 'fC = v >> 7; v = (uint8_t)(v << 1); rA |= v; fN = fZ = rA;',
    'RLA': '{ uint8_t c = fC; fC = v >> 7; v = (uint8_t)((v << 1) | c); rA &= v; fN = fZ = rA; }',
    'SRE': 'fC = v & 1; v >>= 1; rA ^= v; fN = fZ = rA;',
    'RRA': '{ uint8_t c = fC; fC = v & 1; v = (uint8_t)((v >> 1) | (c << 7)); do_adc(v); }',
    'DCP': 'v--; do_cmp(rA, v);',
    'ISC': 'v++; do_sbc(v);',
}

CYC_READ = {'imm': 2, 'zp': 3, 'zpx': 4, 'zpy': 4, 'abs': 4, 'abx': 4, 'aby': 4, 'izx': 6, 'izy': 5}
CYC_WRITE = {'zp': 3, 'zpx': 4, 'zpy': 4, 'abs': 4, 'abx': 5, 'aby': 5, 'izx': 6, 'izy': 6}
CYC_RMW = {'acc': 2, 'zp': 5, 'zpx': 6, 'abs': 6, 'abx': 7, 'aby': 7, 'izx': 8, 'izy': 8}

def read_ops(name, table):
    for mode, code in table.items():
        op(code, name, mode, CYC_READ[mode], ('read', ALU[name]), pagex=mode in ('abx', 'aby', 'izy'))

def rmw_ops(name, table, ill=False):
    for mode, code in table.items():
        op(code, name, mode, CYC_RMW[mode], ('rmw', RMW[name]), writes=mode != 'acc', ill=ill)

read_ops('ORA', dict(imm=0x09, zp=0x05, zpx=0x15, abs=0x0D, abx=0x1D, aby=0x19, izx=0x01, izy=0x11))
read_ops('AND', dict(imm=0x29, zp=0x25, zpx=0x35, abs=0x2D, abx=0x3D, aby=0x39, izx=0x21, izy=0x31))
read_ops('EOR', dict(imm=0x49, zp=0x45, zpx=0x55, abs=0x4D, abx=0x5D, aby=0x59, izx=0x41, izy=0x51))
read_ops('ADC', dict(imm=0x69, zp=0x65, zpx=0x75, abs=0x6D, abx=0x7D, aby=0x79, izx=0x61, izy=0x71))
read_ops('SBC', dict(imm=0xE9, zp=0xE5, zpx=0xF5, abs=0xED, abx=0xFD, aby=0xF9, izx=0xE1, izy=0xF1))
read_ops('CMP', dict(imm=0xC9, zp=0xC5, zpx=0xD5, abs=0xCD, abx=0xDD, aby=0xD9, izx=0xC1, izy=0xD1))
read_ops('CPX', dict(imm=0xE0, zp=0xE4, abs=0xEC))
read_ops('CPY', dict(imm=0xC0, zp=0xC4, abs=0xCC))
read_ops('LDA', dict(imm=0xA9, zp=0xA5, zpx=0xB5, abs=0xAD, abx=0xBD, aby=0xB9, izx=0xA1, izy=0xB1))
read_ops('LDX', dict(imm=0xA2, zp=0xA6, zpy=0xB6, abs=0xAE, aby=0xBE))
read_ops('LDY', dict(imm=0xA0, zp=0xA4, zpx=0xB4, abs=0xAC, abx=0xBC))
read_ops('BIT', dict(zp=0x24, abs=0x2C))

for name, reg, table in (('STA', 'rA', dict(zp=0x85, zpx=0x95, abs=0x8D, abx=0x9D, aby=0x99, izx=0x81, izy=0x91)),
                         ('STX', 'rX', dict(zp=0x86, zpy=0x96, abs=0x8E)),
                         ('STY', 'rY', dict(zp=0x84, zpx=0x94, abs=0x8C)),
                         ('SAX', '(rA & rX)', dict(zp=0x87, zpy=0x97, abs=0x8F, izx=0x83))):
    for mode, code in table.items():
        op(code, name, mode, CYC_WRITE[mode], store(reg), writes=True, ill=name == 'SAX')

rmw_ops('ASL', dict(acc=0x0A, zp=0x06, zpx=0x16, abs=0x0E, abx=0x1E))
rmw_ops('LSR', dict(acc=0x4A, zp=0x46, zpx=0x56, abs=0x4E, abx=0x5E))
rmw_ops('ROL', dict(acc=0x2A, zp=0x26, zpx=0x36, abs=0x2E, abx=0x3E))
rmw_ops('ROR', dict(acc=0x6A, zp=0x66, zpx=0x76, abs=0x6E, abx=0x7E))
rmw_ops('INC', dict(zp=0xE6, zpx=0xF6, abs=0xEE, abx=0xFE))
rmw_ops('DEC', dict(zp=0xC6, zpx=0xD6, abs=0xCE, abx=0xDE))
ILLRMW = dict(zp=0, zpx=0x10, abs=0x08, abx=0x18, aby=0x18 - 4, izx=-4, izy=0x10 - 4)
for name, base in (('SLO', 0x07), ('RLA', 0x27), ('SRE', 0x47), ('RRA', 0x67), ('DCP', 0xC7), ('ISC', 0xE7)):
    rmw_ops(name, dict(zp=base, zpx=base + 0x10, abs=base + 0x08, abx=base + 0x18, aby=base + 0x14,
                       izx=base - 4, izy=base + 0x0C), ill=True)

# LAX
for mode, code in dict(zp=0xA7, zpy=0xB7, abs=0xAF, aby=0xBF, izx=0xA3, izy=0xB3).items():
    op(code, 'LAX', mode, CYC_READ[mode], ('read', ALU['LAX']), pagex=mode in ('aby', 'izy'), ill=True)
op(0xBB, 'LAS', 'aby', 4, ('read', ALU['LAS']), pagex=True, ill=True)

# implied / register ops
def imp(code, name, body, cyc=2, flow='none', ill=False):
    op(code, name, 'imp', cyc, ('raw', body), flow=flow, ill=ill)
imp(0xAA, 'TAX', 'rX = rA; fN = fZ = rX;')
imp(0xA8, 'TAY', 'rY = rA; fN = fZ = rY;')
imp(0x8A, 'TXA', 'rA = rX; fN = fZ = rA;')
imp(0x98, 'TYA', 'rA = rY; fN = fZ = rA;')
imp(0xBA, 'TSX', 'rX = rS; fN = fZ = rX;')
imp(0x9A, 'TXS', 'rS = rX;')
imp(0xE8, 'INX', 'rX++; fN = fZ = rX;')
imp(0xC8, 'INY', 'rY++; fN = fZ = rY;')
imp(0xCA, 'DEX', 'rX--; fN = fZ = rX;')
imp(0x88, 'DEY', 'rY--; fN = fZ = rY;')
imp(0x18, 'CLC', 'fC = 0;')
imp(0x38, 'SEC', 'fC = 1;')
imp(0x58, 'CLI', 'fI = 0; ev_cyc = cyc;')       # let a pending IRQ in
imp(0x78, 'SEI', 'fI = 1;')
imp(0xB8, 'CLV', 'fV = 0;')
imp(0xD8, 'CLD', 'fD = 0;')
imp(0xF8, 'SED', 'fD = 1;')
imp(0xEA, 'NOP', '')
for c in (0x1A, 0x3A, 0x5A, 0x7A, 0xDA, 0xFA):
    imp(c, 'NOP', '', ill=True)
imp(0x48, 'PHA', 'PUSH(rA);', 3)
imp(0x08, 'PHP', 'PUSH(get_p() | 0x30);', 3)
imp(0x68, 'PLA', 'rA = PULL(); fN = fZ = rA;', 4)
imp(0x28, 'PLP', 'set_p(PULL()); ev_cyc = cyc;', 4)

# immediate-only undocumented
def immop(code, name, body, ill=True):
    op(code, name, 'imm', 2, ('raw', body), ill=ill)
for c in (0x80, 0x82, 0x89, 0xC2, 0xE2):
    immop(c, 'NOP', '')
immop(0xEB, 'SBC', 'do_sbc(@B1);')
immop(0x0B, 'ANC', 'rA &= @B1; fN = fZ = rA; fC = rA >> 7;')
immop(0x2B, 'ANC', 'rA &= @B1; fN = fZ = rA; fC = rA >> 7;')
immop(0x4B, 'ALR', 'rA &= @B1; fC = rA & 1; rA >>= 1; fN = fZ = rA;')
immop(0x6B, 'ARR', 'do_arr(@B1);')
immop(0xCB, 'SBX', '{ int t = (rA & rX) - @B1; fC = t >= 0; rX = (uint8_t)t; fN = fZ = rX; }')
immop(0xAB, 'LAX', 'rA = rX = (uint8_t)((rA | 0xEE) & @B1); fN = fZ = rA;')
immop(0x8B, 'XAA', 'rA = (uint8_t)((rA | 0xEE) & rX & @B1); fN = fZ = rA;')

# undocumented NOPs with memory operands
for c in (0x04, 0x44, 0x64):
    op(c, 'NOP', 'zp', 3, ('read', ALU['NOP']), ill=True)
for c in (0x14, 0x34, 0x54, 0x74, 0xD4, 0xF4):
    op(c, 'NOP', 'zpx', 4, ('read', ALU['NOP']), ill=True)
op(0x0C, 'NOP', 'abs', 4, ('read', ALU['NOP']), ill=True)
for c in (0x1C, 0x3C, 0x5C, 0x7C, 0xDC, 0xFC):
    op(c, 'NOP', 'abx', 4, ('read', ALU['NOP']), pagex=True, ill=True)

# unstable stores: value & (high byte of address + 1)
op(0x93, 'SHA', 'izy', 6, ('raw_ea', 'WR(ea, rA & rX & (uint8_t)(((RD16ZP(@B1)) >> 8) + 1));'), writes=True, ill=True)
op(0x9F, 'SHA', 'aby', 5, ('raw_ea', 'WR(ea, rA & rX & (uint8_t)(@B2 + 1));'), writes=True, ill=True)
op(0x9E, 'SHX', 'aby', 5, ('raw_ea', 'WR(ea, rX & (uint8_t)(@B2 + 1));'), writes=True, ill=True)
op(0x9C, 'SHY', 'abx', 5, ('raw_ea', 'WR(ea, rY & (uint8_t)(@B2 + 1));'), writes=True, ill=True)
op(0x9B, 'TAS', 'aby', 5, ('raw_ea', 'rS = rA & rX; WR(ea, rS & (uint8_t)(@B2 + 1));'), writes=True, ill=True)

# branches
for code, name, cond in ((0x10, 'BPL', '!(fN & 0x80)'), (0x30, 'BMI', '(fN & 0x80)'), (0x50, 'BVC', '!fV'),
                         (0x70, 'BVS', 'fV'), (0x90, 'BCC', '!fC'), (0xB0, 'BCS', 'fC'),
                         (0xD0, 'BNE', 'fZ'), (0xF0, 'BEQ', '!fZ')):
    op(code, name, 'rel', 2, ('branch', cond), flow='branch')

# jumps and friends
op(0x4C, 'JMP', 'abs', 3, ('raw', 'pc = @B1 | (@B2 << 8);'), flow='jmp')
op(0x6C, 'JMP', 'ind', 5, ('raw', 'pc = RD(@B1 | (@B2 << 8)) | (RD(((@B1 + 1) & 0xFF) | (@B2 << 8)) << 8);'), flow='jmpi')
op(0x20, 'JSR', 'abs', 6, ('raw', '{ uint16_t r = (uint16_t)(@PC + 2); PUSH(r >> 8); PUSH(r & 0xFF); pc = @B1 | (@B2 << 8); }'), flow='jsr')
op(0x60, 'RTS', 'imp', 6, ('raw', '{ uint16_t l = PULL(); pc = (uint16_t)((l | (PULL() << 8)) + 1); }'), flow='rts')
op(0x40, 'RTI', 'imp', 6, ('raw', '{ set_p(PULL()); uint16_t l = PULL(); pc = (uint16_t)(l | (PULL() << 8)); ev_cyc = cyc; }'), flow='rti')
op(0x00, 'BRK', 'imp', 7, ('raw', '{ uint16_t r = (uint16_t)(@PC + 2); PUSH(r >> 8); PUSH(r & 0xFF); PUSH(get_p() | 0x30); fI = 1; pc = RD(0xFFFE) | (RD(0xFFFF) << 8); }'), flow='brk')
for c in (0x02, 0x12, 0x22, 0x32, 0x42, 0x52, 0x62, 0x72, 0x92, 0xB2, 0xD2, 0xF2):
    op(c, 'JAM', 'imp', 2, ('raw', 'pc = @PC; cpu_jammed = 1;'), flow='jam', ill=True)

assert len(ops) == 256, sorted(set(range(256)) - set(ops))

FLOW = {'none': 'F_NONE', 'branch': 'F_BRANCH', 'jmp': 'F_JMP', 'jmpi': 'F_JMPI', 'jsr': 'F_JSR',
        'rts': 'F_RTS', 'rti': 'F_RTI', 'brk': 'F_BRK', 'jam': 'F_JAM'}

def template(code):
    o = ops[code]
    mode, kind = o['mode'], o['body'][0]
    length = EA[mode][0]
    ea, pen = EA[mode][1], EA[mode][2]
    zp = mode in ZPMODES
    rd = 'RDZ' if zp else 'RD'
    wr = 'WRZ' if zp else 'WR'
    parts = [f'cyc += {o["cyc"]};']
    if o['pagex'] and pen:
        parts.append(f'cyc += {pen};')
    nxt = f'pc = (uint16_t)(@PC + {length});'
    if kind == 'read':
        m = '@B1' if mode == 'imm' else f'{rd}({ea})'
        parts.append(o['body'][1](m))
        parts.append(nxt)
    elif kind == 'store':
        parts.append(f'{wr}({ea}, {o["body"][1]});')
        parts.append(nxt)
    elif kind == 'rmw':
        if mode == 'acc':
            parts.append(f'{{ uint8_t v = rA; {o["body"][1]} rA = v; }}')
        else:
            parts.append(f'{{ uint16_t ea = {ea}; uint8_t v = {rd}(ea); {wr}(ea, v); {o["body"][1]} {wr}(ea, v); }}')
        parts.append(nxt)
    elif kind == 'raw_ea':
        parts.append(f'{{ uint16_t ea = {ea}; {o["body"][1]} }}')
        parts.append(nxt)
    elif kind == 'raw':
        parts.append(o['body'][1])
        if o['flow'] == 'none':
            parts.append(nxt)
    elif kind == 'branch':
        parts.append(f'if ({o["body"][1]}) {{ uint16_t t = (uint16_t)(@PC + 2 + (int8_t)@B1); '
                     f'cyc += 1 + (((@PC + 2) ^ t) >> 8 != 0); pc = t; }} else pc = (uint16_t)(@PC + 2);')
    return ' '.join(p for p in parts if p)

def cstr(s): return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = os.path.join(root, 'src')
interp = ['/* generated by gen/gen_6502.py */', '#include "m6502.h"', '',
          'void cpu_step(void) {', '    uint16_t PCv = pc;', '    uint8_t b1 = RD((uint16_t)(PCv + 1)), b2 = RD((uint16_t)(PCv + 2));',
          '    (void)b1; (void)b2;', '    switch (RD(PCv)) {']
for c in range(256):
    t = template(c).replace('@B1', 'b1').replace('@B2', 'b2').replace('@PC', 'PCv')
    interp.append(f'    case 0x{c:02X}: /* {ops[c]["name"]} {ops[c]["mode"]} */ {t} break;')
interp += ['    }', '}', '']
open(os.path.join(S, 'm6502_interp.c'), 'w').write('\n'.join(interp))
# the same instructions again for the 1541's own 6502 (its registers and memory come from d6502.h)
drv = [l.replace('#include "m6502.h"', '#include "d6502.h"').replace('void cpu_step(void) {', 'void drv_step(void) {') for l in interp]
# base cycles per opcode: lets the drive stop before an instruction that would end past a sync point
drv += ['const uint8_t drv_op_cycles[256] = {'] + ['    ' + ', '.join(str(ops[c]['cyc']) for c in range(r, r + 16)) + ',' for r in range(0, 256, 16)] + ['};', '']
open(os.path.join(S, 'd6502_interp.c'), 'w').write('\n'.join(drv))

tab = ['/* generated by gen/gen_6502.py */', '#include "m6502_tables.h"', '', 'const M6502Op m6502_ops[256] = {']
for c in range(256):
    o = ops[c]
    tab.append(f'    /* {c:02X} */ {{{cstr(o["name"])}, {EA[o["mode"]][0]}, {FLOW[o["flow"]]}, {int(o["writes"])}, '
               f'{int(o["ill"])}, {cstr(template(c))}}},')
tab += ['};', '']
open(os.path.join(S, 'm6502_tables.c'), 'w').write('\n'.join(tab))
print('generated 256 opcodes,', sum(o['ill'] for o in ops.values()), 'undocumented')
