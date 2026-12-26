#!/usr/bin/env bash
set -e

source /home/student/.espressif/v6.1/esp-idf/export.sh >/dev/null
cd /home/student/projekat
exec idf.py "$@" flash monitor
