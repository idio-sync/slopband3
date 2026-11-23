#!/bin/bash
port=$1; shift
for v in "$@"; do
  timeout 1200 python camsession.py $v v6_$v --port $port --shots 215 --speed 1 2>&1 | grep "^start\|^sample\|^back" | cut -c1-40 | sed "s/^/$v /"
done
