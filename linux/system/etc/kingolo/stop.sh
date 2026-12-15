#!/bin/sh
killall5 -15; sleep 1; killall5 -9
sync
mount -o remount,ro / 2>/dev/null
