"""Publish a single live Play View endpoint in the private runtime directory."""
import fcntl,os,re,stat,tempfile
from pathlib import Path

class PlayLease:
    def __init__(self,root):
        self.root=Path(root)
        self.directory=self.root/"appbridge-play-view"
        self.fd=None

    @staticmethod
    def private(st,kind):
        return kind(st.st_mode) and st.st_uid==os.geteuid() and not st.st_mode&0o077

    def __enter__(self):
        if not self.private(self.root.lstat(),stat.S_ISDIR):raise ValueError("Unsafe runtime directory")
        self.directory.mkdir(mode=0o700,exist_ok=True)
        if not self.private(self.directory.lstat(),stat.S_ISDIR):raise ValueError("Unsafe Play View directory")
        fd=os.open(self.directory/"lease",os.O_CREAT|os.O_RDWR|os.O_NOFOLLOW|os.O_CLOEXEC|os.O_NONBLOCK,0o600)
        try:
            if not self.private(os.fstat(fd),stat.S_ISREG):raise ValueError("Unsafe Play View lease")
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            (self.directory/"endpoint").unlink(missing_ok=True)
        except BaseException:
            os.close(fd)
            raise
        self.fd=fd
        return self

    def publish(self,serial,sink,*,native_fence=False):
        if type(native_fence) is not bool:raise ValueError("Native fence selection must be boolean")
        if self.fd is None or not re.fullmatch(r"[1-9][0-9]{0,19}",serial) or int(serial)>=2**64 or not re.fullmatch(r"appbridge_play_view_[0-9a-f]{16}",sink):raise ValueError("Invalid live endpoint")
        fd,name=tempfile.mkstemp(dir=self.directory,prefix="endpoint.")
        try:
            with os.fdopen(fd,"w") as f:f.write(serial+"\n"+sink+"\n"+("native-fence\n" if native_fence else ""))
            os.replace(name,self.directory/"endpoint")
        finally:
            Path(name).unlink(missing_ok=True)

    def __exit__(self,*_):
        try:(self.directory/"endpoint").unlink(missing_ok=True)
        finally:
            os.close(self.fd)
            self.fd=None
