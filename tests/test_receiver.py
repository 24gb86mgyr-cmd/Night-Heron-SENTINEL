import pathlib,sys,unittest
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/"nexus"))
from receiver import Receiver,sign
KEY=b"a"*64
CH="b"*32
BOOT="c"*32
def wire(seq=1,challenge=CH,boot=BOOT,key=KEY,heap=30000,minimum=21000):
    body=f"NH8T|{boot}|{seq}|{challenge}|42|{heap}|{minimum}|-50|1"
    return (body+"|"+sign(key,body)).encode()
class Tests(unittest.TestCase):
    def test_challenge(self):
        r=Receiver(KEY,CH)
        a,s=r.accept(wire(challenge="0"*32))
        self.assertIsNotNone(a);self.assertIsNone(s)
        a,s=r.accept(wire(2))
        self.assertEqual(s["heap_free"],30000)
        body,tag=a.decode().rsplit("|",1);self.assertEqual(tag,sign(KEY,body))
    def test_replay(self):
        r=Receiver(KEY,CH)
        self.assertIsNotNone(r.accept(wire(3))[1])
        self.assertIsNone(r.accept(wire(3))[1])
        self.assertIsNone(r.accept(wire(2))[1])
        self.assertIsNotNone(r.accept(wire(1,boot="d"*32))[1])
        self.assertEqual(r.accept(wire(4)),(None,None))
    def test_bad(self):
        r=Receiver(KEY,CH)
        for packet in [b"",b"x"*301,wire(key=b"x"*64),wire(heap=5),wire()[:-1]+b"!"]:
            self.assertEqual(r.accept(packet),(None,None))
    def test_restart(self):
        r=Receiver(KEY,"e"*32)
        self.assertIsNone(r.accept(wire())[1])
        self.assertIsNotNone(r.accept(wire(2,"e"*32))[1])
if __name__=="__main__":unittest.main()
