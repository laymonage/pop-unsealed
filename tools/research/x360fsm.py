"""Follows the constants through a straight function of the 360 title update, such as one that builds a state machine: lists its calls with the
arguments, so that the added states and transitions can be read off.

Usage: python tools/research/x360fsm.py START END     (hex addresses in out/x360/tu.pe; example: the enemy's state machine, 82748170)
"""
import os, struct, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
IMAGE = open(os.path.join(ROOT, "out", "x360", "tu.pe"), "rb").read()


def rd(a): return struct.unpack_from(">I", IMAGE, a - 0x82000000)[0]


def run(start,end):
    R={i:('?%d'%i,0) for i in range(32)}; R[3]=('this',0); M={}; T={}; out=[]
    a=start
    def s16(x): return x-0x10000 if x&0x8000 else x
    while a<end:
        w=rd(a); op=w>>26; d=(w>>21)&31; ra=(w>>16)&31; rb=(w>>11)&31; imm=s16(w&0xffff)
        if op==14: R[d]=('c',imm) if ra==0 else (R[ra][0],R[ra][1]+imm)
        elif op==15: R[d]=('c',(imm<<16)&0xffffffff) if ra==0 else (R[ra][0],R[ra][1]+(imm<<16))
        elif op==24 and w&0xffff==0: R[ra]=R[d]
        elif op==31 and ((w>>1)&0x3ff)==444 and d==rb: R[ra]=R[d]
        elif op==36: M[(R[ra][0],R[ra][1]+imm)]=R[d]
        elif op==32: R[d]=M.get((R[ra][0],R[ra][1]+imm),('m%x'%a,0))
        elif op==62: M[(R[ra][0],R[ra][1]+(imm&~3))]=M.get('d%d'%d,('?',0)); 
        elif op==58:
            k=(R[ra][0],R[ra][1]+(imm&~3)); M['d%d'%d]=M.get(k,('?',0)); R[d]=('d',0)
        elif w==0x4e800421: # bctrl
            out.append((a,'V',dict(R))); 
            for i in (*range(3,13),0): 
                R[i]=('ret%x'%a,0)
        elif op==18 and w&1:
            t=w&0x3fffffc; t-=(t&0x2000000)<<1; out.append((a,a+t,dict(R)))
            for i in (*range(3,13),0): R[i]=('ret%x'%a,0)
        a+=4
    return out,M


if __name__ == "__main__":
    for at, target, regs in run(int(sys.argv[1], 16), int(sys.argv[2], 16))[0]:
        args = ", ".join("%s%+d" % regs[i] if isinstance(regs[i][0], str) and regs[i][0] != "c" else "%#x" % (regs[i][1] & 0xFFFFFFFF) for i in range(3, 8))
        print("%08x  %s(%s)" % (at, target if isinstance(target, str) else "sub_%08X" % target, args))
