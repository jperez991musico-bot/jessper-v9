# Genera archivos de prueba sintéticos (WAV, NCW, AIFF, NKI estilo Kontakt 2, NKM, monolito, SF2): python3 tools/make_fixtures.py carpeta
import struct, zlib, math, os, random
import sys; D=sys.argv[1] if len(sys.argv) > 1 else 'fx'; os.makedirs(D+'/Samples', exist_ok=True)
def sine(n, f, sr, amp=0.5, ch=1):
    out=[]
    for i in range(n):
        v=int(amp*32767*math.sin(2*math.pi*f*i/sr))
        out += [v]*ch if ch==1 else [v, -v]
    return out
def wav(path, pcm, sr=44100, ch=1, bits=16, root=None, loop=None):
    if bits==16: data=struct.pack('<%dh'%len(pcm),*pcm)
    elif bits==24: data=b''.join(struct.pack('<i',v<<8)[:3] for v in pcm)
    chunks=b'fmt '+struct.pack('<IHHIIHH',16,1,ch,sr,sr*ch*bits//8,ch*bits//8,bits)
    chunks+=b'data'+struct.pack('<I',len(data))+data+(b'\0' if len(data)&1 else b'')
    if root is not None:
        sm=struct.pack('<9I',0,0,0,root,0,0,0,1 if loop else 0,0)
        if loop: sm+=struct.pack('<6I',0,0,loop[0],loop[1]-1,0,0)
        chunks+=b'smpl'+struct.pack('<I',len(sm))+sm
    b=b'RIFF'+struct.pack('<I',4+len(chunks))+b'WAVE'+chunks
    if path: open(path,'wb').write(b)
    return b
# ---- NCW encoder per FORMAT.md (delta + mid/side) ----
def pack_bits(vals,w):
    acc=0;nb=0;out=bytearray()
    for v in vals:
        acc |= (v & ((1<<w)-1))<<nb; nb+=w
        while nb>=8: out.append(acc&255); acc>>=8; nb-=8
    if nb: out.append(acc&255)
    return bytes(out)
def ncw(path, chans, sr=44100, bits=16, midside=False, mode='delta'):
    n=len(chans[0]); nch=len(chans); nb=(n+511)//512
    blocks=[]
    for b in range(nb):
        seg=[ [c[i] if i<n else 0 for i in range(b*512,b*512+512)] for c in chans]
        if midside:
            l,r=seg; seg=[[ (l[i]+r[i])//2 for i in range(512)],[(l[i]-r[i])//2 for i in range(512)]]
            # make exactly invertible: l=m+s, r=m-s requires l+r even; build input so
        bb=b''
        for ci,s in enumerate(seg):
            flags = 1 if (midside and ci==0) else 0
            if mode=='delta':
                d=[s[i+1]-s[i] for i in range(511)]+[0]
                w=max(2,max(abs(x) for x in d).bit_length()+1)
                body=pack_bits(d,w); bw=w; base=s[0]
            else:
                body=pack_bits(s,bits); bw=-bits; base=0
            bb+=bytes([0x16,0x0C,0x9A,0x3E])+struct.pack('<ihHI',base,bw,flags,0)+body
        blocks.append(bb)
    offs=[0]
    for bl in blocks: offs.append(offs[-1]+len(bl))
    blocksOff=120; dataOff=blocksOff+4*(nb+1)
    hdr=bytes([1,0xA8,0x9E,0xD6,0x31,1,0,0])+struct.pack('<HHIIIII',nch,bits,sr,n,blocksOff,dataOff,offs[-1])+struct.pack('<I',0)+b'\0'*84
    b=hdr+b''.join(struct.pack('<I',o) for o in offs)+b''.join(blocks)
    open(path,'wb').write(b); return b
random.seed(1)
c3=sine(5000,130.8,44100); e3=sine(4000,164.8,44100)
wav(D+'/Samples/Piano_C3.wav', c3, root=48, loop=(1000,4000))
wav(D+'/Samples/Piano_E3.wav', e3)
L=[ (random.randint(-3000,3000)//2)*2 for _ in range(1300)]; R=[ (random.randint(-3000,3000)//2)*2 for _ in range(1300)]
# midside exact: need l+r and l-r even -> both even ok
ncw(D+'/Samples/Piano_G3.ncw',[L,R],midside=True)
ncw(D+'/raw.ncw',[c3[:1300]],mode='raw')
open(D+'/expect_ncw.bin','wb').write(struct.pack('<%dh'%2600,*[v for p in zip(L,R) for v in p]))
# ---- AIFF ----
def ext80(x):
    e=int(math.floor(math.log2(x))); m=int(x/2**e*2**63)
    return struct.pack('>HQ',e+16383,m)
pcm=struct.pack('>%dh'%len(e3),*e3)
comm=struct.pack('>hIh',1,len(e3),16)+ext80(44100)
inst=bytes([52,0,0,127,1,127])+struct.pack('>h',0)+struct.pack('>hhh',1,1,2)+struct.pack('>hhh',0,0,0)
mark=struct.pack('>h',2)+struct.pack('>hIB',1,500,0)+b'\0'+struct.pack('>hIB',2,3500,0)+b'\0'
body=b'COMM'+struct.pack('>I',len(comm))+comm+b'MARK'+struct.pack('>I',len(mark))+mark+b'INST'+struct.pack('>I',len(inst))+inst+b'SSND'+struct.pack('>I',len(pcm)+8)+struct.pack('>II',0,0)+pcm
open(D+'/Samples/Piano_E4.aif','wb').write(b'FORM'+struct.pack('>I',4+len(body))+b'AIFF'+body)
# ---- Kontakt 2 style NKI (header + zlib XML) ----
xml='''<?xml version="1.0" encoding="UTF-8"?>
<K2_Container><V name="version" value="4.1.0"/>
<Programs><K2_Program><V name="name" value="Mi Piano &amp; Cuerdas"/>
<Groups><K2_Group><V name="name" value="Grupo 1"/>
 <IntModulators><K2_IntMod><Envelope><V name="envType" value="ahdsr"/><V name="attack" value="15"/><V name="decay" value="300"/><V name="sustain" value="0.7"/><V name="release" value="450"/></Envelope></K2_IntMod></IntModulators>
</K2_Group></Groups>
<Zones>
 <K2_Zone><V name="groupIdx" value="0"/><V name="lowKey" value="0"/><V name="highKey" value="50"/><V name="rootKey" value="48"/><V name="lowVelocity" value="0"/><V name="highVelocity" value="127"/>
   <Sample><V name="file" value="..\\Samples\\Piano_C3.wav"/></Sample>
   <Loops><K2_Loop><V name="mode" value="until_end"/><V name="loopStart" value="1000"/><V name="loopLength" value="3000"/></K2_Loop></Loops></K2_Zone>
 <K2_Zone><V name="groupIdx" value="0"/><V name="lowKey" value="51"/><V name="highKey" value="54"/><V name="rootKey" value="52"/>
   <Sample><V name="file" value="Samples/Piano_E3.wav"/></Sample>
   <Loops><K2_Loop><V name="mode" value="off"/><V name="loopStart" value="10"/><V name="loopLength" value="30"/></K2_Loop></Loops></K2_Zone>
 <K2_Zone><V name="groupIdx" value="0"/><V name="lowKey" value="55"/><V name="highKey" value="127"/><V name="rootKey" value="55"/><V name="lowVelocity" value="64"/>
   <Sample><V name="file" value="Samples/Piano_G3.wav"/></Sample></K2_Zone>
</Zones></K2_Program></Programs></K2_Container>'''
hdr=bytes([0x12,0x90,0xA8,0x7F])+bytes(range(166))  # cabecera de relleno con bytes arbitrarios
open(D+'/Piano.nki','wb').write(hdr+zlib.compress(xml.encode()))
# NKM con dos programas
xml2=xml.replace('<Programs>','<Programs>'+xml[xml.index('<K2_Program>'):xml.index('</K2_Program>')+13].replace('Mi Piano','Segundo'))
open(D+'/Multi.nkm','wb').write(hdr+zlib.compress(xml2.encode()))
# ---- monolito K5+ simulado: NI FC + nombres UTF-16 + WAV incrustados ----
w1=wav(None,c3,root=48); w2=wav(None,e3,root=52)
names=b''.join(struct.pack('<I',len(n))+n.encode('utf-16-le') for n in ['Bajo_C3.wav','Bajo_E3.wav'])
mono=b'/\\ NI FC MTD  /\\'+b'\0'*48+b'\x10\x00'+names+b'\0'*7+w1+b'\0'*3+w2
open(D+'/Bajo_Monolito.nki','wb').write(mono)
# ---- contenedor NI comprimido, sin nombres → librería protegida simulada ----
os.makedirs(D+'/Protegida',exist_ok=True)
open(D+'/Protegida/Strings.nki','wb').write(b'\0'*12+b'hsin'+b'\x01'*40+b'4KIN'+bytes(random.getrandbits(8) for _ in range(3000)))
open(D+'/Protegida/Lib.nicnt','wb').write(b'x')
# ---- SF2 mínimo: 1 preset, 1 instrumento, sample estéreo enlazado + mono ----
def chunk(i,d): return i+struct.pack('<I',len(d))+d+(b'\0' if len(d)&1 else b'')
smp=c3[:2000]+[0]*46+e3[:2000]+[0]*46+e3[:2000]+[0]*46
smpl=struct.pack('<%dh'%len(smp),*smp)
def shdr(n,s,e,ls,le,pitch,link,typ): return n.ljust(20,b'\0')+struct.pack('<IIIIIBbHH',s,e,ls,le,44100,pitch,0,link,typ)
sh=shdr(b'C3',0,2000,100,1900,48,0,1)+shdr(b'EL',2046,4046,0,0,52,2,4)+shdr(b'ER',4092,6092,0,0,52,1,2)+shdr(b'EOS',0,0,0,0,0,0,0)
def gen(op,amt): return struct.pack('<Hh',op,amt)
def rng(op,lo,hi): return struct.pack('<HBB',op,lo,hi)
igen=rng(43,0,50)+gen(54,1)+gen(34,-1200)+gen(38,0)+gen(53,0) + rng(43,51,127)+gen(53,1) + rng(43,51,127)+gen(53,2)
ibag=struct.pack('<HH',0,0)+struct.pack('<HH',5,0)+struct.pack('<HH',7,0)+struct.pack('<HH',9,0)
inst=b'Inst'.ljust(20,b'\0')+struct.pack('<H',0)+b'EOI'.ljust(20,b'\0')+struct.pack('<H',3)
pgen=gen(41,0); pbag=struct.pack('<HH',0,0)+struct.pack('<HH',1,0)
phdr=b'Piano SF2'.ljust(20,b'\0')+struct.pack('<HHHIII',5,0,0,0,0,0)+b'EOP'.ljust(20,b'\0')+struct.pack('<HHHIII',0,0,1,0,0,0)
pdta=b'pdta'+chunk(b'phdr',phdr)+chunk(b'pbag',pbag)+chunk(b'pmod',b'\0'*10)+chunk(b'pgen',pgen+b'\0'*4)+chunk(b'inst',inst)+chunk(b'ibag',ibag)+chunk(b'imod',b'\0'*10)+chunk(b'igen',igen+b'\0'*4)+chunk(b'shdr',sh)
body=chunk(b'LIST',b'INFO'+chunk(b'ifil',struct.pack('<HH',2,1)))+chunk(b'LIST',b'sdta'+chunk(b'smpl',smpl))+chunk(b'LIST',pdta)
open(D+'/Test.sf2','wb').write(b'RIFF'+struct.pack('<I',4+len(body))+b'sfbk'+body)
print('ok')
