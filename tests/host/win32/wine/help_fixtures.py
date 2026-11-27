"""Authored CHM metadata, based on the Free Pascal CHM reader's structures."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import struct


def binary_index():
    def entry(name, topics, see_also=None, depth=0):
        text=(name+'\0').encode('utf-16le')
        data=struct.pack('<HHIII',2 if see_also else 0,depth,0,0,len(topics))
        data+=(see_also+'\0').encode('utf-16le') if see_also else b''.join(struct.pack('<I',i) for i in topics)
        return text+data+struct.pack('<II',1,0)
    data=entry('Alpha',[0])+entry('Alias',[],see_also='Alpha')+entry('Multiple',[0,1],depth=1)
    header=bytearray(76)
    struct.pack_into('<HHH',header,0,0x293b,0x402,2048)
    header[6:9]=b'X44'
    struct.pack_into('<IIIIHIIII',header,26,0,0,0xffffffff,1,1,3,1252,0x409,1)
    leaf=struct.pack('<HHII',2048-12-len(data),3,0xffffffff,0xffffffff)+data
    return bytes(header)+leaf.ljust(2048,b'\0')


def binary_members():
    """A coherent two-topic binary index, including every indirection."""
    names=b'sub/second.htm\0First topic\0Second topic\0'
    first=names.index(b'First topic');second=names.index(b'Second topic')
    urls=bytearray();table=bytearray();topics=bytearray()
    for i,(title,path) in enumerate(((first,b'first.htm'),(second,b'sub/second.htm'))):
        offset=len(urls);urls+=bytes(8)+path+b'\0'
        table+=struct.pack('<III',0,i,offset)
        topics+=struct.pack('<IIIHH',0,title,i*12,0,0)
    return {'/$WWKeywordLinks/BTree':binary_index(),'/$WWAssociativeLinks/BTree':binary_index(),
            '/#STRINGS':names,'/#TOPICS':bytes(topics),'/#URLTBL':bytes(table),'/#URLSTR':bytes(urls)}
