# Requirements and hazards: the TOML in docs/ is edited, its Markdown is generated.
PYTHON ?= python3

.PHONY: genreq checkreq hooks

# Check the TOML, then regenerate the Markdown.
genreq:
	$(PYTHON) tools/requirements.py

# Fail if the TOML is wrong or the Markdown is out of date.
checkreq:
	$(PYTHON) tools/requirements.py --check

# Run .githooks/ in this clone. Once per clone: git does not do it by itself.
hooks:
	git config core.hooksPath .githooks
