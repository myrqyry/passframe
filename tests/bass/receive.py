import os, socket, struct, subprocess, sys, tempfile
with tempfile.TemporaryDirectory() as root:
    sockets = {}
    for name in ("music", "hits"):
        s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        s.bind(f"{root}/appbridge-{name}.sock")
        s.settimeout(1)
        sockets[name] = s
    subprocess.run(["dotnet", sys.argv[1]], env={**os.environ, "XDG_RUNTIME_DIR":root}, check=True)
    for name, s in sockets.items():
        last = 0
        expected = 0.25 if name == "music" else 0.5
        for i in range(4):
            p = s.recv(4096)
            magic, version, frames, ts = struct.unpack_from("<IHHQ", p)
            assert (magic, version, frames) == (0x31425041, 2, 256)
            assert ts > last
            if i % 2: assert abs(ts-last-256*1e9/44100) < 2
            last = ts
            samples = struct.unpack_from("<512f",p,16)
            assert all(abs(x-expected)<0.001 for x in samples), (name, samples[:8])
        s.close()
        print(name, "received four native-rate packets with expected samples")
