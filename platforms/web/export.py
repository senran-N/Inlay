"""Write only the supplied relative site files, with stable ZIP member metadata."""
from pathlib import Path
import os
import sys
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

archive = Path(sys.argv[1])
with tempfile.NamedTemporaryFile(dir=archive.parent, prefix=archive.name + ".", suffix=".tmp", delete=False) as f:
    temp = Path(f.name)
try:
    with ZipFile(temp, "w") as output:
        for name in sorted(sys.argv[2:]):
            member = ZipInfo(name)  # Fixed ZIP epoch, independent of local timestamps.
            member.create_system = 3
            member.external_attr = 0o100644 << 16
            output.writestr(member, Path(name).read_bytes(), compress_type=ZIP_DEFLATED, compresslevel=6)
    os.replace(temp, archive)
finally:
    temp.unlink(missing_ok=True)
