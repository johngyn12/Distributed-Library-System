"""Integration tests. Build the C programs first; Python uses only stdlib."""
import concurrent.futures as cf
import socket, subprocess, tempfile, time
from pathlib import Path
ROOT=Path(__file__).resolve().parent
with tempfile.TemporaryDirectory() as tmp:
    with socket.socket() as s:
        s.bind(('127.0.0.1',0)); port=s.getsockname()[1]
    def start():
        p=subprocess.Popen([str(ROOT/'server'),str(port),str(Path(tmp)/'test.db')],stdout=subprocess.DEVNULL)
        for _ in range(100):
            try:
                with socket.create_connection(('127.0.0.1',port),timeout=.2): return p
            except OSError: time.sleep(.02)
        p.terminate(); raise RuntimeError('Server did not start')
    def call(msg,fragment=False):
        with socket.create_connection(('127.0.0.1',port),timeout=3) as s:
            if fragment:
                for b in msg.encode(): s.sendall(bytes([b]))
            else: s.sendall(msg.encode())
            f=s.makefile('rb'); rows=[]
            while True:
                line=f.readline()
                if line==b'.\n': return b''.join(rows).decode()
                if not line: raise AssertionError('Missing frame terminator')
                rows.append(line)
    p=start()
    try:
        assert 'The C Programming Language' in call('SEARCH\t\n',True)
        with cf.ThreadPoolExecutor(max_workers=12) as pool:
            results=list(pool.map(lambda i:call(f'BORROW\tu{i}\t1\n'),range(12)))
        assert sum(r.startswith('OK') for r in results)==1
        winner=results.index(next(r for r in results if r.startswith('OK')))
        assert 'The C Programming Language' in call(f'LOANS\tu{winner}\n')
        assert call(f'BORROW\tu{winner}\t1\n').startswith('ERR')
        assert call('RETURN\tstranger\t1\n').startswith('ERR')
        assert call('BOGUS\n').startswith('ERR')
        assert call('BORROW\tu\t-1\n').startswith('ERR')
        assert call('BORROW\tu\t999\n').startswith('ERR')
        assert call('x'*600+'\n').startswith('ERR')
        # Multiple frames in a single TCP write.
        with socket.create_connection(('127.0.0.1',port),timeout=3) as s:
            s.sendall(b'SEARCH\tOperating\nLOANS\tnobody\n')
            f=s.makefile('rb')
            for _ in range(2):
                assert f.readline().startswith(b'OK')
                while f.readline()!=b'.\n': pass
        p.terminate(); p.wait(); p=start()
        assert 'The C Programming Language' in call(f'LOANS\tu{winner}\n')
        assert call(f'RETURN\tu{winner}\t1\n').startswith('OK')
        assert call(f'LOANS\tu{winner}\n')=='OK\n'
        demo=subprocess.run([str(ROOT/'client'),'127.0.0.1',str(port)],input='SEARCH Operating\nBORROW demo 2\nLOANS demo\nRETURN demo 2\nQUIT\n',text=True,capture_output=True,timeout=5)
        assert demo.returncode==0 and 'Operation completed' in demo.stdout
        print('PASS: search, borrow, return, loans, concurrency (12 clients), persistence, invalid input, TCP framing, C client')
    finally:
        p.terminate(); p.wait()
