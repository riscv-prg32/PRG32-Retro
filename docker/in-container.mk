# Targets run inside the reference image (compose.yaml). Each target only
# calls scripts in tools/ so it can also be run natively for debugging.
PY ?= python3
ARTIFACTS ?= artifacts
export SOURCE_DATE_EPOCH ?= 1764547200

.PHONY: test corpus screenshots verify

test:
	$(PY) -m coverage run --source=prg32retro -m unittest discover -s tests -v
	$(PY) -m coverage report --fail-under=0

corpus:
	$(PY) tools/build_corpus.py --out $(ARTIFACTS)

screenshots: corpus
	$(PY) tools/build_corpus.py --out $(ARTIFACTS) --screenshots docs/figures/screens
	$(PY) tools/gallery.py

verify: test corpus
	$(PY) tools/verify.py --artifacts $(ARTIFACTS) --golden reproducibility/golden.sha256
