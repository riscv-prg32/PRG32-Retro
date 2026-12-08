# Host-side facade over the Docker Compose services. `make verify` is the
# reproducibility contract (docs/reproducibility.md).
COMPOSE ?= docker compose

.PHONY: image dev test corpus screenshots verify unit

image:
	$(COMPOSE) build verify

dev:
	$(COMPOSE) run --rm dev

test:
	$(COMPOSE) run --rm test

corpus:
	$(COMPOSE) run --rm corpus

screenshots:
	$(COMPOSE) run --rm screenshots

verify:
	$(COMPOSE) run --rm verify

# Pure-Python unit tests on the host, without Docker.
unit:
	python3 -m unittest discover -s tests -v
