"""Offline checks. No connection to a Switch is needed."""
import base64
import hashlib
import hmac
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.fernet import InvalidToken
import onyx_mcp as m


class Tests(unittest.TestCase):
    def test_installer(self):
        with tempfile.TemporaryDirectory() as d, patch.object(m,"TRANSFER",Path(d)), \
                patch.object(m,"credentials",return_value=("192.168.4.2",b"unused")), \
                patch.object(m.ftplib,"FTP") as client:
            ftp=client.return_value.__enter__.return_value
            call=lambda **kw: m.invoke("onyx_install",kw)["text"]
            for name in ("../bad.nsp","test.nro","bad.nsp"):
                (Path(d)/"bad.nsp").write_bytes(b"invalid")
                with self.assertRaises(ValueError):
                    call(action="install",filename=name)
            client.assert_not_called()
            self.assertIn("available",call(action="check"))
            ftp.storbinary.assert_not_called()
            name="Sample homebrew.nsp"
            package=b"PFS0"+bytes(500000)
            (Path(d)/name).write_bytes(package)
            ftp.cwd.side_effect=m.ftplib.error_perm("550 Not available")
            with self.assertRaises(ValueError):
                call(action="install",filename=name)
            ftp.storbinary.assert_not_called()
            ftp.cwd.side_effect=None
            def store(cmd,source,blocksize,callback):
                self.assertEqual(cmd,"STOR "+name)
                while block:=source.read(blocksize):
                    callback(block)
                return "226 OK"
            ftp.storbinary.side_effect=store
            self.assertIn(str(len(package)),call(action="install",filename=name))
            ftp.cwd.assert_called_with("/install")
            ftp.mkd.assert_not_called()
            ftp.storbinary.side_effect=None
            ftp.storbinary.return_value="226 OK"
            with self.assertRaises(ValueError):
                call(action="install",filename=name)

    def test_game_session(self):
        with patch.object(m,"request",return_value=b"not_attached") as req:
            for op in ("game_attach","game_detach"):
                self.assertFalse(m.TOOLS["onyx_"+op]["annotations"]["readOnlyHint"])
                m.invoke("onyx_"+op,{})
                req.assert_called_with(op)
                with self.assertRaises(ValueError):
                    m.invoke("onyx_"+op,{"pid":1})

    def test_game_watch(self):
        args={"region":"main","offset":"0x1a","format":"f32"}
        with patch.object(m,"request",return_value=b"3FC00000") as req:
            self.assertEqual(m.invoke("onyx_watch",args)["text"],"1.5 (0x3FC00000)")
            req.assert_called_once_with("watch main 000000000000001a 4")
            self.assertEqual(len(req.call_args.args[0]),29)
            for bad in ({"region":"process"},{"offset":"-10"},{"format":"blob"},{"size":100}):
                with self.assertRaises(ValueError):
                    m.invoke("onyx_watch",args|bad)

    def test_sd(self):
        with patch.object(m,"request") as req:
            req.return_value=b"more\ndir\tFolder\nfile\tA B\n"
            listing=json.loads(m.invoke("onyx_ls",{"path":"/"})["text"])
            self.assertEqual(listing["next"],2)
            req.assert_called_with(b"\1list\0/\x000\0")
            req.return_value=b"\xff\0a"
            self.assertEqual(m.invoke("onyx_read",{"path":"/test","encoding":"base64"})["text"],"/wBh")
            req.side_effect=[b"Ready",b"Saved"]
            m.invoke("onyx_write",{"path":"/test","data":"abc"})
            req.assert_called_with(b"\1chunk\0/test\x000\0abc")
            for path in ("../../escape","/../x","/a//b","/a\0b","sdmc:/file"):
                with self.assertRaises(ValueError):
                    m.invoke("onyx_stat",{"path":path})
            with self.assertRaises(ValueError):
                m.invoke("onyx_file",{"action":"move","path":"/a"})

    def test_transfer(self):
        with tempfile.TemporaryDirectory() as d, patch.object(m,"TRANSFER",Path(d)), patch.object(m,"sd") as sd:
            args={"path":"/file","filename":"test.bin","action":"pull"}
            for bad in ("..","../bad","a:b","NUL.txt","file."):
                with self.assertRaises(ValueError):
                    m.invoke("onyx_transfer",args|{"filename":bad})
            sd.assert_not_called()
            meta=f"file {m.BLOCK+2} 123".encode()
            sd.side_effect=[meta,b"z"*m.BLOCK,b"xy",meta,b"OK"]
            m.invoke("onyx_transfer",args)
            sd.assert_called_with("pulled","/file",str(m.BLOCK+2))
            self.assertEqual((Path(d)/"test.bin").read_bytes(),b"z"*m.BLOCK+b"xy")
            sd.side_effect=[b"Ready",str(m.BLOCK).encode(),b"Saved"]
            m.invoke("onyx_transfer",args|{"action":"push"})
            sd.assert_called_with("chunk","/file",str(m.BLOCK),b"xy")
            sd.side_effect=[meta,b"short",b"OK"]
            with self.assertRaises(ValueError):
                m.invoke("onyx_transfer",args|{"filename":"broken.bin"})
            self.assertFalse((Path(d)/"broken.bin").exists())
            sd.assert_called_with("pull_error","/file",str(m.BLOCK+2))
            sd.side_effect=[b"file 0 123",b"",b"file 0 123",b"OK"]
            m.invoke("onyx_transfer",args|{"filename":"empty.bin"})
            sd.assert_called_with("pulled","/file","0")
            sd.side_effect=[b"file 1 123",ValueError("Invalid file operation"),b"x",b"file 1 123"]
            m.invoke("onyx_transfer",args|{"filename":"legacy.bin"})
            self.assertEqual((Path(d)/"legacy.bin").read_bytes(),b"x")

    def test_pair_pin(self):
        import re
        source = (Path(__file__).resolve().parents[1] / "source/bridge.cpp").read_text(encoding="utf8")
        group = source.split("group[256] = {")[1].split("};")[0]
        prime = int("".join(re.findall(r"0x(..)", group)), 16)
        self.assertEqual(prime, m.FFDHE2048)

        class Peer:
            nonce = bytes(range(16))
            buffer = nonce
            key = None

            def recv_into(self, view):
                part = self.buffer[:len(view)]
                view[:len(part)] = part
                self.buffer = self.buffer[len(part):]
                return len(part)

            def sendall(self, data):
                if self.key is None:
                    assert data[:16] == b"ONYX-PAIR-V2-000"
                    remote = data[16:]
                    exponent = 2**254 + 42
                    local = pow(2, exponent, prime).to_bytes(256, "big")
                    shared = pow(int.from_bytes(remote, "big"), exponent, prime).to_bytes(256, "big")
                    self.key = hmac.digest(self.nonce, shared + remote + local + b"0042", "sha256")
                    self.buffer = local
                elif data == hmac.digest(self.key, b"pc", "sha256"):
                    self.buffer = hmac.digest(self.key, b"switch", "sha256")

        peer = Peer()
        self.assertEqual(m.enroll(peer, "0042"), peer.key[:16])
        with self.assertRaises((OSError, ValueError)):
            m.enroll(Peer(), "0043")
        for bad in ("42", "12345", "a123", "0" * 32):
            with self.assertRaises(ValueError):
                m.enroll(Peer(), bad)

    def test_stdio(self):
        lines = [
            {"method":"initialize","id":1,"params":{"protocolVersion":"2025-06-18"}},
            {"method":"notifications/initialized"},
            {"method":"tools/list","id":2},
            {"method":"tools/call","id":3,"params":{"name":"onyx_scroll","arguments":{"percent":101}}},
            {"method":"ping","id":4},
        ]
        proc = subprocess.run([sys.executable, "-I", m.__file__],
                              input="".join(json.dumps(dict(o,jsonrpc="2.0"))+"\n" for o in lines),
                              capture_output=True,text=True,check=True)
        responses = list(map(json.loads,proc.stdout.splitlines()))
        self.assertEqual([r["id"] for r in responses],[1,2,3,4])
        self.assertEqual(responses[0]["result"]["protocolVersion"],"2025-06-18")
        self.assertEqual(len(responses[1]["result"]["tools"]),len(m.TOOLS))
        self.assertTrue(responses[2]["result"]["isError"])

    def test_transport(self):
        # Independent binary encoder, mirroring the console wire format.
        secret = os.urandom(16)
        def server(s, case, data):
            with s:
                remote = os.urandom(16)
                s.sendall(remote)
                local = m.recv_exact(s,16)
                def key(kind):
                    return hmac.digest(secret, b"ONX1"+bytes([kind])+remote+local, "sha256")
                assert m.recv_exact(s,32)==key(1)
                s.sendall(key(1 if case=="wrong_peer" else 2))
                if case=="wrong_peer": return
                n,=struct.unpack(">I",m.recv_exact(s,4))
                buf=m.recv_exact(s,n)
                assert buf[0]==128 and hmac.compare_digest(hmac.digest(key(3)[:16],buf[:-32],"sha256"),buf[-32:])
                dec=Cipher(algorithms.AES(key(3)[16:]),modes.CBC(buf[9:25])).decryptor()
                msg=dec.update(buf[25:-32])+dec.finalize()
                assert msg[:-msg[-1]]==data
                out=b"\0"+data[:256]
                out+=bytes([16-len(out)%16])*(16-len(out)%16)
                iv=os.urandom(16)
                enc=Cipher(algorithms.AES(key(4)[16:]),modes.CBC(iv)).encryptor()
                raw=b"\x80"+bytes(8)+iv+enc.update(out)+enc.finalize()
                raw+=hmac.digest(key(4)[:16],raw,"sha256")
                if case=="modified": raw=raw[:-1]+bytes([raw[-1]^1])
                s.sendall(struct.pack(">I",len(raw)))
                s.sendall(raw)
        for case,data in [("ok",b"status"),("ok",os.urandom(1024*1024)),("wrong_peer",b"test"),("modified",b"test")]:
            a,b=socket.socketpair()
            t=threading.Thread(target=server,args=(b,case,data))
            t.start()
            with a:
                a.settimeout(3)
                if case=="ok":
                    self.assertEqual(m.exchange(a,secret,data),data[:256])
                else:
                    with self.assertRaises((ValueError,InvalidToken)):
                        m.exchange(a,secret,data)
            t.join()

    @unittest.skipUnless(os.name=="nt","Windows DPAPI")
    def test_local_secret(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(m,"PAIR_FILE",Path(tmp)/"pair"):
            key=os.urandom(16)
            m.store("192.168.4.2",key)
            self.assertNotIn(key,m.PAIR_FILE.read_bytes())
            self.assertEqual(m.credentials(),("192.168.4.2",key))

    def test_arguments(self):
        for host in ("8.8.8.8","localhost","127.0.0.1","::1"):
            with self.assertRaises(ValueError): m.address(host)
        with patch.object(m,"request") as req:
            for name,args in [("key",{"button":"power"}),("logs",{"source":"../bridge.key"}),
                              ("save",{"action":"restore","index":0,"title_id":"0"*15}),
                              ("deploy",{"path":"other.nro"}),("set",{"field":"developer","value":1}),
                              ("profile",{"action":"delete"}),("scroll",{"percent":False})]:
                with self.assertRaises(ValueError): m.invoke("onyx_"+name,args)
            req.assert_not_called()
            req.return_value=b"\xff\xd8photo\xff\xd9"
            img=m.invoke("onyx_screen",{})
            self.assertEqual(base64.b64decode(img["data"]),req.return_value)
            req.return_value=b"ok"
            m.invoke("onyx_save",{"action":"backup","index":2,"title_id":"a"*16})
            req.assert_called_with("save backup AAAAAAAAAAAAAAAA 2")

    @unittest.skipUnless((m.ROOT/"onyxshell.nro").exists() and (m.ROOT/"core"/"onyxcore.nsp").exists(),"Build core and UI first")
    def test_deploy(self):
        build=m.read_build()
        core,=struct.unpack_from("<I",build,4)
        self.assertEqual(build[:4],b"OXB1")
        self.assertEqual(build[8:8+core],(m.ROOT/"core"/"onyxcore.nsp").read_bytes())
        self.assertEqual(build[8+core:],(m.ROOT/"onyxshell.nro").read_bytes())
        for bad in (b"",build[8+core:],b"PFS0"+b"\0"*0x200):
            with self.assertRaises(ValueError): m.check_core(bad)
        with self.assertRaises(ValueError): m.check_resources(build[8:8+core])
        digest=hashlib.sha256(build).hexdigest().encode()
        def console(answer,game=False):
            status=b'{"game_active":true}' if game else b'{"game_active":false}'
            return patch.object(m,"request",side_effect=lambda op: status if op=="status" else answer)
        with console(b"pending "+digest) as req:
            m.invoke("onyx_deploy",{})
            req.assert_called_with(b"\0"+build)
        with console(b"bad digest"):
            with self.assertRaises(ValueError): m.invoke("onyx_deploy",{})
        with console(b"pending "+digest,game=True) as req:             # a running game: refuse before the upload
            with self.assertRaises(ValueError): m.invoke("onyx_deploy",{})
            req.assert_called_once_with("status")


if __name__=="__main__":
    unittest.main()
