#!/usr/bin/env python3
"""Crawl all code reachable from C64 OS IRQ/NMI/BRK vectors in a memory snapshot.

Reports every zero-page write instruction found, so compiler registers can be
placed in bytes the interrupt path never touches. Memory model: $01 = $36
(BASIC out, KERNAL ROM in, I/O in). I/O region is not executable; indirect
jumps resolve through the snapshot's current vector values.
"""
import sys

ram = open('ram.bin', 'rb').read()[2:]
rom = open('rom.bin', 'rb').read()[2:]

def rd(a):
    a &= 0xffff
    if 0xe000 <= a:
        return rom[a - 0xe000]
    if 0xd000 <= a <= 0xdfff:
        return None          # I/O: unreadable statically
    return ram[a]

# opcode -> (mnemonic, mode, length)
M = {}
def op(code, mn, mode, ln):
    M[code] = (mn, mode, ln)

# Full documented 6502 set (+ common stable illegals as execution barriers)
for base, mn in ((0x00,'BRK'),(0x40,'RTI'),(0x60,'RTS'),(0x08,'PHP'),(0x28,'PLP'),
                 (0x48,'PHA'),(0x68,'PLA'),(0x88,'DEY'),(0xa8,'TAY'),(0xc8,'INY'),
                 (0xe8,'INX'),(0xca,'DEX'),(0x98,'TYA'),(0xaa,'TAX'),(0x8a,'TXA'),
                 (0x9a,'TXS'),(0xba,'TSX'),(0x18,'CLC'),(0x38,'SEC'),(0x58,'CLI'),
                 (0x78,'SEI'),(0xb8,'CLV'),(0xd8,'CLD'),(0xf8,'SED'),(0xea,'NOP')):
    op(base, mn, 'imp', 1)
for code, mn in ((0x10,'BPL'),(0x30,'BMI'),(0x50,'BVC'),(0x70,'BVS'),
                 (0x90,'BCC'),(0xb0,'BCS'),(0xd0,'BNE'),(0xf0,'BEQ')):
    op(code, mn, 'rel', 2)
op(0x4c,'JMP','abs',3); op(0x6c,'JMP','ind',3); op(0x20,'JSR','abs',3)
for mn, codes in {
    'ORA':{0x09:'imm',0x05:'zp',0x15:'zpx',0x0d:'abs',0x1d:'abx',0x19:'aby',0x01:'izx',0x11:'izy'},
    'AND':{0x29:'imm',0x25:'zp',0x35:'zpx',0x2d:'abs',0x3d:'abx',0x39:'aby',0x21:'izx',0x31:'izy'},
    'EOR':{0x49:'imm',0x45:'zp',0x55:'zpx',0x4d:'abs',0x5d:'abx',0x59:'aby',0x41:'izx',0x51:'izy'},
    'ADC':{0x69:'imm',0x65:'zp',0x75:'zpx',0x6d:'abs',0x7d:'abx',0x79:'aby',0x61:'izx',0x71:'izy'},
    'SBC':{0xe9:'imm',0xe5:'zp',0xf5:'zpx',0xed:'abs',0xfd:'abx',0xf9:'aby',0xe1:'izx',0xf1:'izy'},
    'CMP':{0xc9:'imm',0xc5:'zp',0xd5:'zpx',0xcd:'abs',0xdd:'abx',0xd9:'aby',0xc1:'izx',0xd1:'izy'},
    'LDA':{0xa9:'imm',0xa5:'zp',0xb5:'zpx',0xad:'abs',0xbd:'abx',0xb9:'aby',0xa1:'izx',0xb1:'izy'},
    'STA':{0x85:'zp',0x95:'zpx',0x8d:'abs',0x9d:'abx',0x99:'aby',0x81:'izx',0x91:'izy'},
    'LDX':{0xa2:'imm',0xa6:'zp',0xb6:'zpy',0xae:'abs',0xbe:'aby'},
    'STX':{0x86:'zp',0x96:'zpy',0x8e:'abs'},
    'LDY':{0xa0:'imm',0xa4:'zp',0xb4:'zpx',0xac:'abs',0xbc:'abx'},
    'STY':{0x84:'zp',0x94:'zpx',0x8c:'abs'},
    'CPX':{0xe0:'imm',0xe4:'zp',0xec:'abs'},
    'CPY':{0xc0:'imm',0xc4:'zp',0xcc:'abs'},
    'BIT':{0x24:'zp',0x2c:'abs'},
    'ASL':{0x0a:'imp',0x06:'zp',0x16:'zpx',0x0e:'abs',0x1e:'abx'},
    'LSR':{0x4a:'imp',0x46:'zp',0x56:'zpx',0x4e:'abs',0x5e:'abx'},
    'ROL':{0x2a:'imp',0x26:'zp',0x36:'zpx',0x2e:'abs',0x3e:'abx'},
    'ROR':{0x6a:'imp',0x66:'zp',0x76:'zpx',0x6e:'abs',0x7e:'abx'},
    'INC':{0xe6:'zp',0xf6:'zpx',0xee:'abs',0xfe:'abx'},
    'DEC':{0xc6:'zp',0xd6:'zpx',0xce:'abs',0xde:'abx'},
}.items():
    for code, mode in codes.items():
        ln = {'imp':1,'imm':2,'zp':2,'zpx':2,'zpy':2,'izx':2,'izy':2,
              'rel':2,'abs':3,'abx':3,'aby':3,'ind':3}[mode]
        op(code, mn, mode, ln)

STORE = {'STA','STX','STY'}
RMW   = {'ASL','LSR','ROL','ROR','INC','DEC'}
READ  = {'LDA','LDX','LDY','ORA','AND','EOR','ADC','SBC','CMP','CPX','CPY','BIT'}

visited = set()
parent = {}           # pc -> predecessor pc (for provenance traces)
ROOTS = {0xce6d: 'IRQ', 0xce2e: 'NMI', 0x03df: 'BRK', 0xfe43: 'NMI-ROM', 0xff48: 'IRQ-ROM'}
queue = list(ROOTS)
zp_writes = {}        # zp addr -> set of (pc, desc)
zp_reads = {}         # zp addr -> set of pc
ind_stores = []       # (pc, pointer zp addr)
unknown = []          # (pc, reason)
banking = []          # pc of writes to $00/$01

def note_zp(addr, pc, desc):
    zp_writes.setdefault(addr, set()).add((pc, desc))

while queue:
    pc = queue.pop()
    while pc not in visited:
        visited.add(pc)
        b = rd(pc)
        if b is None:
            unknown.append((pc, 'exec in I/O')); break
        if b not in M:
            unknown.append((pc, 'illegal opcode $%02x' % b)); break
        mn, mode, ln = M[b]
        o1 = rd(pc + 1) if ln > 1 else 0
        o2 = rd(pc + 2) if ln > 2 else 0
        if o1 is None or o2 is None:
            unknown.append((pc, 'operand in I/O')); break
        ea = o1 | (o2 << 8)

        if mn in READ or mn in RMW:
            if mode == 'zp':
                zp_reads.setdefault(o1, set()).add(pc)
            elif mode in ('zpx','zpy'):
                zp_reads.setdefault(o1, set()).add(pc)   # indexed base
            elif mode in ('abs','abx','aby') and ea <= 0xff:
                zp_reads.setdefault(ea, set()).add(pc)
        if mode in ('izx','izy'):
            zp_reads.setdefault(o1, set()).add(pc)       # pointer bytes
            zp_reads.setdefault((o1+1)&0xff, set()).add(pc)
        if mn in STORE or mn in RMW:
            kind = 'rmw' if mn in RMW else 'store'
            if mode == 'zp':
                note_zp(o1, pc, '%s %s $%02x' % (mn, kind, o1))
            elif mode in ('zpx', 'zpy'):
                note_zp(o1, pc, '%s %s $%02x,%s (indexed: may reach $%02x..$ff)'
                        % (mn, kind, o1, mode[-1].upper(), o1))
            elif mode == 'izy' or mode == 'izx':
                ind_stores.append((pc, o1))
            elif mode in ('abs', 'abx', 'aby') and ea <= 0xff:
                note_zp(ea, pc, '%s %s abs $%04x' % (mn, kind, ea))
            if mode in ('abs',) and ea in (0, 1):
                banking.append(pc)

        if mn == 'JMP':
            if mode == 'abs':
                parent.setdefault(ea, pc); pc = ea; continue
            tv_lo, tv_hi = rd(ea), rd((ea & 0xff00) | ((ea + 1) & 0xff))
            if tv_lo is None or tv_hi is None:
                unknown.append((pc, 'jmp (ind) via I/O $%04x' % ea)); break
            tgt = tv_lo | (tv_hi << 8)
            unknown.append((pc, 'jmp ($%04x) -> $%04x (snapshot value)' % (ea, tgt)))
            parent.setdefault(tgt, pc); pc = tgt; continue
        if mn == 'JSR':
            parent.setdefault(ea, pc)
            queue.append(ea)
            pc += ln; continue
        if mn in ('RTS', 'RTI'):
            break
        if mn == 'BRK':
            break
        if mode == 'rel':
            off = o1 - 256 if o1 >= 128 else o1
            parent.setdefault(pc + 2 + off, pc)
            queue.append(pc + 2 + off)
            pc += ln; continue
        parent.setdefault(pc + ln, pc)
        pc += ln

print('visited %d instructions' % len(visited))
print('\n== Zero-page writes reachable from IRQ/NMI/BRK ==')
for a in sorted(zp_writes):
    for pc, desc in sorted(zp_writes[a]):
        print('$%02x written at $%04x: %s' % (a, pc, desc))
print('\n== Zero-page reads (addr: pc list) ==')
for a in sorted(zp_reads):
    print('$%02x read at %s' % (a, ','.join('$%04x' % p for p in sorted(zp_reads[a]))))
touched = sorted(set(zp_writes) | set(zp_reads))
print('\n== ALL ZP bytes touched by IRQ/NMI/BRK paths ==')
print(' '.join('%02x' % a for a in touched))
free = [a for a in range(0x02, 0x100) if a not in touched]
runs, start = [], None
for a in range(0x02, 0x101):
    if a < 0x100 and a in free:
        if start is None: start = a
    else:
        if start is not None: runs.append((start, a-1)); start = None
print('\n== Untouched runs ==')
print(' '.join('$%02x-$%02x(%d)' % (s, e, e-s+1) for s, e in runs))
print('\n== Indirect stores (dest unknown, via ZP pointer) ==')
for pc, ptr in sorted(set(ind_stores)):
    print('at $%04x via pointer $%02x/$%02x' % (pc, ptr, ptr + 1))
print('\n== Unresolved/notes ==')
for pc, r in sorted(set(unknown)):
    print('$%04x: %s' % (pc, r))
print('\n== Banking register writes ==')
for pc in sorted(set(banking)):
    print('$%04x writes $00/$01' % pc)

def trace(pc):
    seen, path = set(), []
    while pc is not None and pc not in seen:
        seen.add(pc); path.append(pc)
        if pc in ROOTS:
            return '%s: %s' % (ROOTS[pc], ' <- '.join('$%04x' % p for p in path[:12]))
        pc = parent.get(pc)
    return 'lost: ' + ' <- '.join('$%04x' % p for p in path[:12])

print('\n== Provenance of interesting ZP touches ==')
for a in (0x10, 0x24, 0x25, 0x2b, 0x2c, 0x2d, 0x2e, 0x39, 0x41, 0x43,
          0xb3, 0xd1, 0xd2, 0x0e, 0x55):
    pcs = set(zp_reads.get(a, set())) | {p for p, d in zp_writes.get(a, set())}
    for pc in sorted(pcs):
        print('$%02x @ $%04x  %s' % (a, pc, trace(pc)))
