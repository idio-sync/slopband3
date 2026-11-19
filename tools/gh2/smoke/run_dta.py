"""Runs a .dta script in a band3 started with --http_enabled=true --http_allow_scripts=true
(test only): comments stripped, sent to the web server's /execute.
usage: run_dta.py <script.dta> <port>"""
import sys
import urllib.parse
import urllib.request

lines = []
for line in open(sys.argv[1], encoding='utf-8-sig'):
    if ';' in line:
        line = line[:line.index(';')]
    if line.strip():
        lines.append(line.rstrip())
script = '\n'.join(lines)
url = f'http://127.0.0.1:{sys.argv[2]}/execute?script=' + urllib.parse.quote(script, safe='')
with urllib.request.urlopen(url, timeout=10) as r:
    print(r.status, r.read().decode())
