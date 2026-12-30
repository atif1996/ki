# Requirements and hazards: the TOML in docs/ is edited, its Markdown is generated.
# Needs Python 3.11 or later. To choose one: make genreq PYTHON=python3.12, or set
# PYTHON in the environment, which the pre-commit hook then uses too.
ifeq ($(OS),Windows_NT)
PYTHON ?= python
else
PYTHON ?= python3
endif

.PHONY: genreq checkreq hooks

# Check the TOML, then regenerate the Markdown.
genreq:
	$(PYTHON) tools/requirements.py

# Fail if the TOML is wrong or the Markdown is out of date.
checkreq:
	$(PYTHON) tools/requirements.py --check

# Run .githooks/pre-commit at each commit in this clone. Once per clone.
hooks:
	$(PYTHON) tools/requirements.py --install-hook
