.PHONY: build test clean install lint

BINARY := crcd
OUTPUT_DIR := ../output/Linux

GO := go
GOFLAGS := -ldflags="-s -w"

build:
	$(GO) build $(GOFLAGS) -o $(OUTPUT_DIR)/$(BINARY) ./cmd/crcd/
	@echo "Built: $(OUTPUT_DIR)/$(BINARY)"

build-linux-amd64:
	GOOS=linux GOARCH=amd64 $(GO) build $(GOFLAGS) -o $(OUTPUT_DIR)/$(BINARY)-linux-amd64 ./cmd/crcd/
	@echo "Built: $(OUTPUT_DIR)/$(BINARY)-linux-amd64"

build-linux-arm64:
	GOOS=linux GOARCH=arm64 $(GO) build $(GOFLAGS) -o $(OUTPUT_DIR)/$(BINARY)-linux-arm64 ./cmd/crcd/
	@echo "Built: $(OUTPUT_DIR)/$(BINARY)-linux-arm64"

test:
	$(GO) test -v -race ./...

test-cover:
	$(GO) test -v -race -coverprofile=coverage.out ./...
	$(GO) tool cover -html=coverage.out -o coverage.html

lint:
	golangci-lint run ./... 2>/dev/null || echo "Install golangci-lint: go install github.com/golangci/golangci-lint/cmd/golangci-lint@latest"

clean:
	rm -f $(OUTPUT_DIR)/$(BINARY)*
	rm -f coverage.out coverage.html

install: build
	sudo cp $(OUTPUT_DIR)/$(BINARY) /usr/local/bin/
	sudo mkdir -p /etc/crc /var/log/crc
	@if [ ! -f /etc/crc/config.json ]; then \
		sudo cp configs/config.example.json /etc/crc/config.json; \
	fi
	sudo cp systemd/crcd.service /etc/systemd/system/
	sudo systemctl daemon-reload
	@echo "Installed. Edit /etc/crc/config.json, then:"
	@echo "  sudo systemctl enable --now crcd"

fmt:
	$(GO) fmt ./...

vet:
	$(GO) vet ./...

deps:
	$(GO) mod tidy
	$(GO) mod verify

all: deps fmt vet test build
