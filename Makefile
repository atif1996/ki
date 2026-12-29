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

# Install the pre-commit hook in this clone. Once per clone, and again when it changes.
# It is a copy: with core.hooksPath set to .githooks, any branch checked out could add hooks.
hooks:
	@if [ "$$(git config --local core.hooksPath)" = .githooks ]; then \
	    git config --local --unset core.hooksPath; fi
	@if git config core.hooksPath; then \
	    echo "core.hooksPath is set to the folder above, so git would not run this hook" >&2; exit 1; fi
	@hook="$$(git rev-parse --git-common-dir)/hooks/pre-commit"; \
	if [ -e "$$hook" ] && ! grep -q 'Turn it on with: make hooks' "$$hook"; then \
	    echo "$$hook exists and is not this one: add .githooks/pre-commit to it" >&2; exit 1; fi; \
	mkdir -p "$$(dirname "$$hook")" && cp .githooks/pre-commit "$$hook" && chmod +x "$$hook" && \
	echo "installed $$hook"
