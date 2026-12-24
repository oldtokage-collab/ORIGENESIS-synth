#!/bin/bash
# Takes away everything ORIGENESIS's install.sh put on the system (v0.98.10);
# asks before deleting the data or the program. See install.sh.
#
#   ~/ORIGENESIS/bin/uninstall.sh [--yes] [--dry-run] [--delete-data] [--delete-program]
exec "$(dirname "$0")/install.sh" --uninstall "$@"
