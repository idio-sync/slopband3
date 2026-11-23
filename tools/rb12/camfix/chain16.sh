#!/bin/bash
# usage: chain16.sh <port> <venue...>   forced pass of all16.txt per venue, tag h_<venue>
port=$1; shift
for v in "$@"; do
  timeout 1500 python camsession.py $v h_$v --port $port --wait 1 --speed 0.3 --force @all16.txt 2>&1 | grep "^start\|^back" | cut -c1-60 | sed "s/^/$v /"
done
