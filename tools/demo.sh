#!/usr/bin/env bash
# Builds and flashes the two firmwares of the group demo (Lab10): the normal node, and
# the same node with the replay attack.
#
#   tools/demo.sh build TEAM_ID [MHZ]        both builds; about 5 min
#   tools/demo.sh flash normal|attack PORT   flash a finished build, then open the monitor
#
# MHZ is 868.1, 868.3 or 868.5. Without it the team_id picks the channel: 0-19 are the
# demonstrator's IDs and use 868.5 MHz, 20 and above use 868.1 MHz. 868.5 MHz is for the
# demo only: test on 868.1 or 868.3, so a test never disturbs a demo (Lab10 p.1).
set -euo pipefail
cd "$(dirname "$0")/.."

usage() { sed -n '2,10s/^# \{0,1\}//p' "$0"; exit 2; }
fail() { echo "ERROR: $*" >&2; exit 1; }

need_idf() {
    command -v idf.py >/dev/null || fail "no idf.py. First run: source ~/.espressif/tools/activate_idf_v6.1.sh"
}

dir_of() {
    case "$1" in
        normal) echo build_demo ;;
        attack) echo build_demo_attack ;;
        *) usage ;;
    esac
}

# The settings that matter, as they came out in the generated configuration
expect() {
    grep -qxF -- "$2" "$1/sdkconfig" || fail "$1: expected $2, found: $(grep -F -- "${2%%=*}" "$1/sdkconfig" || echo nothing)"
}

build_one() {   # kind team_id khz overlays
    local dir; dir=$(dir_of "$1")
    # Old settings would win over the overlays, so start from nothing
    mkdir -p "$dir"
    rm -f "$dir/sdkconfig" "$dir/cw1_node.bin"
    printf 'CONFIG_CW1_TEAM_ID=%s\nCONFIG_CW1_LORA_FREQ_868_%s=y\n' "$2" "${3:3:1}" > "$dir/team.defaults"
    echo "== $1: team_id $2, $3 kHz, in $dir"
    idf.py -B "$dir" -D SDKCONFIG="$dir/sdkconfig" \
        -D SDKCONFIG_DEFAULTS="$4;$dir/team.defaults" build > "$dir/build.txt" 2>&1 \
        || { tail -n 30 "$dir/build.txt" >&2; fail "$1 did not build (all of it: $dir/build.txt)"; }
    expect "$dir" "CONFIG_CW1_TEAM_ID=$2"
    expect "$dir" "CONFIG_CW1_LORA_FREQ_KHZ=$3"
    expect "$dir" "CONFIG_CW1_USE_DEMO_KEY=y"
    expect "$dir" "CONFIG_CW1_SEQ_FORCE=-1"
    expect "$dir" 'CONFIG_PARTITION_TABLE_FILENAME="partitions.csv"'
    if [ "$1" = attack ]; then
        expect "$dir" "CONFIG_CW1_ATTACK_BUILD=y"
        expect "$dir" 'CONFIG_CW1_BROKER_URI=""'
    else
        expect "$dir" "# CONFIG_CW1_ATTACK_BUILD is not set"
        expect "$dir" "CONFIG_CW1_SIM_NODES=0"
        expect "$dir" 'CONFIG_CW1_MQTT_TOPIC="COMP0221/swarm/0/state"'
    fi
    grep -E '^CONFIG_CW1_(TEAM_ID|LORA_FREQ_KHZ|USE_DEMO_KEY|ATTACK_BUILD|NTP_SERVER|BROKER_URI|MQTT_TOPIC)=' "$dir/sdkconfig" | sed 's/^CONFIG_CW1_/   /'
}

case "${1:-}" in
build)
    [ $# -eq 2 ] || [ $# -eq 3 ] || usage
    [[ "$2" =~ ^(0|[1-9][0-9]{0,2})$ ]] && [ "$2" -le 255 ] || fail "team_id must be 0 to 255"
    case "${3:-}" in
        868.1|868.3|868.5) khz=$(( ${3/./} * 100 )) ;;
        "") if [ "$2" -lt 20 ]; then khz=868500; else khz=868100; fi ;;
        *) fail "the channel must be 868.1, 868.3 or 868.5" ;;
    esac
    need_idf
    if [ "$khz" = 868500 ]; then echo "DEMO builds (868.5 MHz)"; else echo "TEST builds (${khz:0:3}.${khz:3:1} MHz)"; fi
    build_one normal "$2" "$khz" "sdkconfig.defaults;sdkconfig.demo"
    build_one attack "$2" "$khz" "sdkconfig.defaults;sdkconfig.demo;test/sdkconfig.attack_demo"
    echo "Both are ready. Next: tools/demo.sh flash normal PORT"
    ;;
flash)
    [ $# -eq 3 ] || usage
    dir=$(dir_of "$2")
    [ -f "$dir/cw1_node.bin" ] || fail "no finished build in $dir. First run: tools/demo.sh build TEAM_ID"
    need_idf
    echo "$2: $(grep -E '^CONFIG_CW1_(TEAM_ID|LORA_FREQ_KHZ)=' "$dir/sdkconfig" | sed 's/^CONFIG_CW1_//' | tr '\n' ' ')"
    # esptool directly, so that nothing is ever rebuilt here
    (cd "$dir" && python -m esptool --chip esp32 -p "$3" -b 460800 --before default-reset --after hard-reset write-flash "@flash_args")
    exec idf.py -B "$dir" -p "$3" monitor
    ;;
*) usage ;;
esac
