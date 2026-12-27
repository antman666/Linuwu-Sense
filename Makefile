# Linuwu-Sense external kernel module.
#
# `make` and `make clean` are developer-facing Kbuild wrappers.
# `make install` / `make uninstall` are manual DKMS fallbacks only.
# Distribution packages must install the sources and dkms.conf under /usr/src
# and let the distribution's DKMS integration manage the module lifecycle.

.DEFAULT_GOAL := all
SHELL := /bin/sh

PROJECT_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
KVER ?= $(shell uname -r)
KDIR ?= /lib/modules/$(KVER)/build

DKMS ?= dkms
DKMS_PACKAGE ?= linuwu-sense
DKMS_VERSION ?= $(strip $(shell cat "$(PROJECT_DIR)/VERSION" 2>/dev/null))
DKMS_SOURCE_DIR := /usr/src/$(DKMS_PACKAGE)-$(DKMS_VERSION)
MANUAL_MARKER := .linuwu-sense-manual-install
MODULE_NAME := linuwu_sense

.PHONY: all modules clean install remove uninstall \
	check-kdir check-version check-root check-dkms

all: modules

modules: check-kdir
	$(MAKE) -C "$(KDIR)" M="$(PROJECT_DIR)" modules

clean: check-kdir
	$(MAKE) -C "$(KDIR)" M="$(PROJECT_DIR)" clean

check-kdir:
	@test -d "$(KDIR)" || { \
		echo "ERROR: Kernel build directory not found: $(KDIR)" >&2; \
		exit 1; \
	}

check-version:
	@test -n "$(DKMS_VERSION)" || { \
		echo "ERROR: VERSION is missing or empty." >&2; \
		exit 1; \
	}
	@printf '%s\n' "$(DKMS_VERSION)" | \
		grep -Eq '^[A-Za-z0-9][A-Za-z0-9.+_-]*$$' || { \
		echo "ERROR: Invalid DKMS_VERSION: $(DKMS_VERSION)" >&2; \
		exit 1; \
	}

check-root:
	@test "$$(id -u)" -eq 0 || { \
		echo "ERROR: Root privileges are required. Use sudo." >&2; \
		exit 1; \
	}

check-dkms:
	@command -v "$(DKMS)" >/dev/null 2>&1 || { \
		echo "ERROR: DKMS is not installed." >&2; \
		exit 1; \
	}

# Manual installation for source checkouts. Distribution packages must NOT
# call this target; they install the source tree and rely on native DKMS hooks.
install: check-version check-root check-dkms
	@set -eu; \
	source_dir="$(DKMS_SOURCE_DIR)"; \
	if [ -e "$$source_dir" ]; then \
		echo "ERROR: $$source_dir already exists." >&2; \
		echo "If installed by a distribution package, use that package manager." >&2; \
		exit 1; \
	fi; \
	stage=$$(mktemp -d); \
	added=0; \
	cleanup() { \
		if [ "$$added" -eq 1 ]; then \
			"$(DKMS)" remove -m "$(DKMS_PACKAGE)" -v "$(DKMS_VERSION)" --all \
				>/dev/null 2>&1 || true; \
		fi; \
		rm -rf -- "$$stage" "$$source_dir"; \
	}; \
	trap cleanup EXIT; \
	trap 'exit 1' HUP INT TERM; \
	install -d "$$stage/src"; \
	install -m 0644 "$(PROJECT_DIR)/Kbuild" "$$stage/Kbuild"; \
	install -m 0644 "$(PROJECT_DIR)/Makefile" "$$stage/Makefile"; \
	install -m 0644 "$(PROJECT_DIR)/VERSION" "$$stage/VERSION"; \
	cp -a "$(PROJECT_DIR)/src/." "$$stage/src/"; \
	sed 's/@PACKAGE_VERSION@/$(DKMS_VERSION)/g' \
		"$(PROJECT_DIR)/dkms.conf.in" > "$$stage/dkms.conf"; \
	touch "$$stage/$(MANUAL_MARKER)"; \
	install -d "$$source_dir"; \
	cp -a "$$stage/." "$$source_dir/"; \
	added=1; \
	"$(DKMS)" add -m "$(DKMS_PACKAGE)" -v "$(DKMS_VERSION)"; \
	"$(DKMS)" install -m "$(DKMS_PACKAGE)" -v "$(DKMS_VERSION)" -k "$(KVER)"; \
	trap - EXIT HUP INT TERM; \
	rm -rf -- "$$stage"; \
	echo "Installed $(DKMS_PACKAGE)/$(DKMS_VERSION) through DKMS for $(KVER)."

# Only remove a source-tree installation created by this Makefile. A package
# manager owns /usr/src for packaged installations and must perform removal.
remove uninstall: check-version check-root check-dkms
	@set -eu; \
	source_dir="$(DKMS_SOURCE_DIR)"; \
	if [ ! -f "$$source_dir/$(MANUAL_MARKER)" ]; then \
		echo "ERROR: No Makefile-managed installation found at $$source_dir." >&2; \
		echo "Remove package-managed installations with the distribution package manager." >&2; \
		exit 1; \
	fi; \
	if [ -d "/sys/module/$(MODULE_NAME)" ]; then \
		command -v modprobe >/dev/null 2>&1 || { \
			echo "ERROR: modprobe is required to unload $(MODULE_NAME)." >&2; \
			exit 1; \
		}; \
		modprobe -r "$(MODULE_NAME)" || { \
			echo "ERROR: $(MODULE_NAME) is in use; refusing to remove it." >&2; \
			exit 1; \
		}; \
	fi; \
	"$(DKMS)" remove -m "$(DKMS_PACKAGE)" -v "$(DKMS_VERSION)" --all; \
	rm -rf -- "$$source_dir"; \
	echo "Removed $(DKMS_PACKAGE)/$(DKMS_VERSION) from DKMS."
