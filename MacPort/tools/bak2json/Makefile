# bak2json: BR master data from the SQL Server backups (see README.md)
PYTHON ?= python3

all: extract

# write MacPort/cae-lobby/data/master/*.json, data/procs/*.sql, manifest.json
extract:
	$(PYTHON) bak2json.py extract

# verify backups, client cross-checks and that the tracked output is up to date (exit 1 on mismatch)
check:
	$(PYTHON) bak2json.py --check

info:
	$(PYTHON) bak2json.py info

# unit tests (synthetic pages) + integration tests (skipped when DB/*.bak is not on this machine)
test:
	$(PYTHON) -m unittest discover -s tests -v

.PHONY: all extract check info test
