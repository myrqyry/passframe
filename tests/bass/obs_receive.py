import os, pathlib, subprocess, sys, tempfile, time
with tempfile.TemporaryDirectory() as root:
    env={**os.environ,"XDG_RUNTIME_DIR":root}
    with open("build/bass-obs.log","w+") as log:
        r=subprocess.Popen(["build/bass-obs-test","music","hits"],env=env,stdout=log,stderr=subprocess.STDOUT)
        try:
            for _ in range(100):
                if all(pathlib.Path(root,f"appbridge-{name}.sock").exists() for name in ("music","hits")): break
                if r.poll() is not None: raise RuntimeError("OBS receiver exited early")
                time.sleep(.02)
            else: raise RuntimeError("OBS receiver not ready")
            subprocess.run(["dotnet",sys.argv[1],"--stream","music","hits"],env=env,check=True,timeout=8)
            assert r.wait(timeout=8)==0
        finally:
            if r.poll() is None: r.terminate(); r.wait(timeout=5)
            log.seek(0); print(log.read())
