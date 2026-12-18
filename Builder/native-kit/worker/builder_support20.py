"""Build paths, digests and tool invocation shared by the Android release scripts."""
import hashlib
from pathlib import Path
import shutil
import subprocess
from zipfile import ZIP_STORED, ZipFile, ZipInfo


ROOT = Path(__file__).resolve().parents[1]
PROFILE = ROOT / "profiles" / "ipa.properties"
TRIPLE = "aarch64-linux-android26"


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run(*argv, log=None):
    command = [str(arg) for arg in argv]
    if log is None:
        subprocess.run(command, cwd=ROOT, check=True)
        return ""
    result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding="utf-8", errors="replace")
    log.write_text(result.stdout, encoding="utf-8")
    if result.returncode:
        raise RuntimeError(f"{Path(command[0]).name} a échoué. Voir {log}.")
    return result.stdout


def package_unsigned(base, destination, members):
    shutil.copyfile(base, destination)
    with ZipFile(destination, "a", compression=ZIP_STORED) as archive:
        for name, path in members.items():
            archive.writestr(ZipInfo(name), path.read_bytes())
