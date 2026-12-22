#!/system/bin/sh
# One-shot boot hook (Magisk / KernelSU / APatch service.d). Installed only when the
# ROM has never booted, so no settings_*.xml existed for the recovery zip to patch.
i=0
while [ "$(getprop sys.boot_completed)" != "1" ] && [ $i -lt 300 ]; do sleep 2; i=$((i+1)); done
n=0
while [ $n -lt 30 ]; do
  settings put global device_provisioned 1
  settings put secure user_setup_complete 1
  settings put system setup_wizard_has_run 1
  if [ "$(settings get global device_provisioned)" = "1" ] && [ "$(settings get secure user_setup_complete)" = "1" ]; then
    rm -f "$0"; exit 0
  fi
  n=$((n+1)); sleep 3
done
