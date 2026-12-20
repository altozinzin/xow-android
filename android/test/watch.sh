#!/system/bin/sh
# Diagnostic helper (root): every second, saves new kernel messages and the
# state of xow's threads and of runnable/stuck tasks to /data/local/tmp,
# flushed to flash so the trace survives a frozen box and a power cycle.
# When a task is stuck in the kernel for a while, asks the kernel for the
# backtraces of all CPUs and of blocked tasks (magic SysRq l and w).
# Start:  nohup sh /data/local/tmp/watch.sh >/dev/null 2>&1 &
out=/data/local/tmp/watch.log
kern=/data/local/tmp/kernel.log
logcat -s xow:V -v time -f /data/local/tmp/xowlog.txt &
echo 1 > /proc/sys/kernel/sysrq
dmesg -c > $kern
stuck=0
idle='do_sys_poll|poll_schedule_timeout|futex_wait_queue_me|do_select|hrtimer_nanosleep|SyS_epoll_wait|ep_poll'
while true; do
    {
        echo "== $(date +%T) up $(cut -d' ' -f1 /proc/uptime)"
        for t in $(grep -l '^xow$' /proc/[0-9]*/task/*/comm 2>/dev/null); do
            t=${t%/comm}
            w=$(cat $t/wchan)
            echo "xow ${t##*/} $(cut -d' ' -f3,39 $t/stat) $w | $(cat $t/syscall)"
            echo "$w" | grep -qE "^($idle)$" || sed 's/^/    /' $t/stack
        done
        grep -iE 'ehci|ohci|usb' /proc/interrupts | tr -s ' ' | sed 's/^/irq /'
        found=0
        for p in $(cat /proc/[0-9]*/task/*/stat 2>/dev/null | awk '$3=="D"||$3=="R"{print $1}'); do
            d=$(ls -d /proc/[0-9]*/task/$p 2>/dev/null | head -n 1)
            [ -n "$d" ] || continue
            st=$(cut -d' ' -f3,39 $d/stat)
            wc=$(cat $d/wchan)
            echo "$st $p $(cat $d/comm) $wc"
            case "$st" in D*) sed 's/^/    /' $d/stack ;; esac
            case "$st $wc" in D*rcu*|D*usb*|D*input*) found=1 ;; esac
            if [ $found = 1 ] && [ $stuck -lt 3 ]; then
                stuck=$((stuck + 1))
                echo "-- sysrq l w ($stuck)"
                echo l > /proc/sysrq-trigger
                echo w > /proc/sysrq-trigger
                dmesg -c | grep -v 'avc:' >> $kern
                sync
            fi
        done
    } >> $out 2>&1
    dmesg -c | grep -v 'avc:' >> $kern
    sync
    sleep 1
done
