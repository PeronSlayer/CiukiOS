"""Original tiny MPEG-1 and QuickTime 2 fixtures, no external encoders."""
# SPDX-License-Identifier: MIT
import struct

def bits(*fields):
    s=''.join(f'{v:0{n}b}' for v,n in fields)
    return int(s+'0'*(-len(s)%8),2).to_bytes((len(s)+7)//8,'big')

def mpeg(layer=2,video_pts=None,audio_pts=None):
    sequence=b'\0\0\1\xb3'+bits((16,12),(16,12),(1,4),(3,4),(1,18),(1,1),(20,10),(0,1),(0,1),(0,1))
    picture=b'\0\0\1\0'+bits((0,10),(1,3),(65535,16),(0,1))
    slice_=b'\0\0\1\1'+bits((8,5),(0,1),(1,1),(1,1),*sum(([(4,3),(2,2)] for _ in range(4)),[]),(0,2),(2,2),(0,2),(2,2))
    video=sequence+picture+slice_+picture+slice_+b'\0\0\1\xb7'
    audio=(b'\xff\xff\x10\xc0'+bytes(28)) if layer==1 else (b'\xff\xfb\x10\xc0'+bytes(100)) if layer==3 else b'\xff\xfd\x10\xc0'+bytes(100)
    def pes(id,data):
        pts=video_pts if id==0xe0 else audio_pts
        prefix=b'\x0f' if pts is None else bytes((0x21|(((pts>>30)&7)<<1),(pts>>22)&255,((pts>>14)&0xfe)|1,(pts>>7)&255,((pts<<1)&0xfe)|1))
        return b'\0\0\1'+bytes([id])+struct.pack('>H',len(data)+len(prefix))+prefix+data
    return b'\0\0\1\xba\x21\0\1\0\1\x80\0\1'+pes(0xe0,video)+pes(0xc0,audio)+b'\0\0\1\xb9'

def atom(kind,payload):return struct.pack('>I4s',8+len(payload),kind)+payload

def table(kind,rows):return atom(kind,bytes(4)+struct.pack('>I',len(rows))+b''.join(struct.pack('>'+'I'*len(r),*r) for r in rows))

def quicktime(codec=b'raw ',frames=None,audio=True,depth=24,durations=None,edits=None,audio_codec=b'twos',audio_bits=16,video=True,audio_samples=None):
    if frames is None:frames=[bytes([255,0,0])*16,bytes([0,255,0])*16]
    sound=struct.pack('>H',0x100)+bytes(32) if audio_codec==b'ima4' else bytes((128,255,0,127)) if audio_bits==8 else struct.pack('>4h',-32768,-1,0,32767)
    if not video:frames=[]
    if audio_samples is not None:
        assert audio_codec!=b'ima4' and audio_samples>0 and audio_samples%4==0
        sound*=audio_samples//4
    count_audio=1 if audio_codec==b'ima4' else len(sound)//(audio_bits//8)
    data=b''.join(frames)+(sound if audio else b'')
    mdat=atom(b'mdat',data)
    def track(video):
        count=len(frames) if video else count_audio
        desc=bytearray(86 if video else 36)
        struct.pack_into('>I4s',desc,0,len(desc),codec if video else audio_codec)
        struct.pack_into('>H',desc,14,1)
        if video:struct.pack_into('>HH',desc,32,4,4);struct.pack_into('>Hh',desc,82,depth,-1)
        else:struct.pack_into('>HH',desc,24,1,audio_bits);struct.pack_into('>I',desc,32,8000<<16)
        sample_sizes=[len(f) for f in frames] if video else [34] if audio_codec==b'ima4' else [audio_bits//8]*count_audio
        stsz=atom(b'stsz',bytes(4)+struct.pack('>II',0,count)+b''.join(struct.pack('>I',n) for n in sample_sizes))
        stbl=atom(b'stbl',atom(b'stsd',bytes(4)+struct.pack('>I',1)+desc)+table(b'stts',[(1,d) for d in durations] if video and durations else [(count,40 if video else 64 if audio_codec==b'ima4' else 1)])+
          table(b'stsc',[(1,count,1)])+stsz+table(b'stco',[(8 if video else 8+sum(map(len,frames)),)]))
        dref=atom(b'dref',bytes(4)+struct.pack('>I',1)+atom(b'alis',struct.pack('>I',1)))
        mdhd=atom(b'mdhd',bytes(12)+struct.pack('>II',1000 if video else 8000,count*(40 if video else 1))+bytes(4))
        hdlr=atom(b'hdlr',bytes(4)+b'mhlr'+(b'vide' if video else b'soun')+bytes(12))
        elst=atom(b'edts',table(b'elst',edits)) if video and edits else b''
        return atom(b'trak',elst+atom(b'mdia',mdhd+hdlr+atom(b'minf',atom(b'dinf',dref)+stbl)))
    return mdat+atom(b'moov',atom(b'mvhd',bytes(12)+struct.pack('>I',1000)+bytes(4))+(track(True) if video else b'')+(track(False) if audio else b''))

def rle_frame(rgb):
    body=bytearray(b'\0\0')
    for _ in range(4):body+=b'\1\xfc'+bytes(rgb)+b'\xff'
    return struct.pack('>I',len(body)+4)+body

def rpza_frame(rgb555):return b'\xe1\0\0\7\xa0'+struct.pack('>H',rgb555)

def jpeg_frame():
    def marker(code,p):return bytes((255,code))+struct.pack('>H',len(p)+2)+p
    quant=marker(0xdb,b'\0'+bytes([1])*64)
    sof=marker(0xc0,b'\x08'+struct.pack('>HH',4,4)+b'\x01\x01\x11\0')
    dht=marker(0xc4,b'\0\1'+bytes(15)+b'\0'+b'\x10\1'+bytes(15)+b'\0')
    sos=marker(0xda,b'\x01\x01\0\0\x3f\0')
    return b'\xff\xd8'+quant+sof+dht+sos+b'\x3f\xff\xd9'

def smc_frame(color):return b'\0\0\0\6\x60'+bytes([color])


def elementary(layer):
    data=mpeg(layer)
    at=data.index(b'\0\0\1\xc0')+6
    size=int.from_bytes(data[at-2:at],'big')
    return data[at+1:at+size]


def rpza_four_color():return b'\xe1\0\0\x0d\xc0\x7c\0\x03\xe0\0\xff\x55\xaa'
