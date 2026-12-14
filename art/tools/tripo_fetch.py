"""Save a Tripo model delivery (a signed model_url from tripo_get_model_asset) to a local file.

    python -I art/tools/tripo_fetch.py <dest.glb> <url>

Uses curl (Tripo's CDN refuses Python's urllib client). The URL is short-lived and is not printed."""
import subprocess
import sys

dest, url = sys.argv[1], sys.argv[2]
r = subprocess.run(['curl', '-s', '-o', dest, '-w', '%{http_code} %{size_download}', url], capture_output=True, text=True)
code, size = (r.stdout.split() + ['?', '?'])[:2]
print(dest, code, size)
sys.exit(0 if code == '200' else 1)
