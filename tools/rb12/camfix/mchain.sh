#!/bin/bash
port=$1; shift
for v in "$@"; do
  timeout 900 python camsession.py $v mb_$v --port $port --wait 1 --multi --force @mbs_$v.txt 2>&1 | grep "^start\|^back" | cut -c1-40 | sed "s/^/$v /"
done
