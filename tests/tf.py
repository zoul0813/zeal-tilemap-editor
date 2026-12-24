"""Read/seed the supplied disposable ZealFS v2 test volume, not a general editor."""
import struct

class TF:
    def __init__(self, data):
        self.data = bytearray(data)
        self.base = struct.unpack_from('<I', self.data, 454)[0] * 512
        assert self.data[self.base:self.base+2] == b'Z\x02'
        self.bitmap_len,_,shift = struct.unpack_from('<HHB',self.data,self.base+2)
        self.page = 256 << shift
        assert self.page == 2048 and self.bitmap_len == 256, 'unexpected base TF layout'
        self.fat = self.base+self.page
        self.root = self.base+((7+self.bitmap_len+31)&~31)

    def u16(self, at):
        return struct.unpack_from('<H',self.data,at)[0]

    def entries(self, parent):
        start = self.at(parent) if parent else self.root
        end = self.at(parent+1)
        for pos in range(start,end,32):
            flags,name,page,n = struct.unpack_from('<B16sHI',self.data,pos)
            if flags&128:
                yield pos, name.split(b'\0',1)[0].decode(), page, n, bool(flags&1)

    def at(self, page):
        return self.base+self.page*page

    def alloc(self):
        for p in range(3,(len(self.data)-self.base)//self.page):
            off=self.base+7+p//8
            mask=1<<(p&7)
            if not self.data[off]&mask:
                self.data[off]|=mask
                struct.pack_into('<H',self.data,self.base+4,self.u16(self.base+4)-1)
                return p
        raise ValueError('fixture too large')

    def entry(self, parent, name, page, length, directory=False):
        assert len(name.encode())<=15
        start=self.at(parent) if parent else self.root
        for i in range(start,self.at(parent+1),32):
            if not self.data[i]&128:
                struct.pack_into('<B16sHI',self.data,i,128+directory,name.encode(),page,length)
                return
        raise ValueError('fixture directory full')

    def mkdir(self, parent, name):
        p=self.alloc()
        self.data[self.at(p):self.at(p+1)]=bytes(self.page)
        self.entry(parent,name,p,self.page,True)
        return p

    def write(self, parent,name,content):
        pages=[self.alloc() for _ in range(max(1,(len(content)+self.page-1)//self.page))]
        self.entry(parent,name,pages[0],len(content))
        for i,p in enumerate(pages):
            chunk=content[i*self.page:(i+1)*self.page]
            self.data[self.at(p):self.at(p)+len(chunk)]=chunk
            struct.pack_into('<H',self.data,self.fat+2*p,pages[i+1] if i+1<len(pages) else 0)

    def read(self,path):
        a=0
        components=path.split('/')
        for i,c in enumerate(components):
            _,_,a,n,d=next(e for e in self.entries(a) if e[1]==c)
            assert d==(i+1<len(components))
        out=bytearray()
        while n:
            used=min(n,self.page)
            assert a
            out.extend(self.data[self.at(a):self.at(a)+used]);n-=used
            a=self.u16(self.fat+2*a)
        return bytes(out)
