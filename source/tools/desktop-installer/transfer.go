package main

import (
	"bytes"
	"fmt"
)

type installFile struct {
	menu, name string
	data       []byte
	mode       uint32
}

type bundleRunner interface {
	runBundle(command string, input []byte, limit int) ([]byte, error)
}

func transferMenus(r remoteRunner, tx string, files []installFile, staging bool) error {
	var input bytes.Buffer
	var header []byte
	limit := 1
	for _, file := range files {
		if staging {
			fmt.Fprintf(&input, "new-%s/%s %d %o\n", file.menu, file.name, len(file.data), file.mode)
			input.Write(file.data)
		} else {
			fmt.Fprintf(&input, "%s/%s\n", file.menu, file.name)
		}
		header = fmt.Appendf(header[:0], "%d %o\n", len(file.data), file.mode)
		limit += len(header) + len(file.data)
	}
	operation, directory := "stage", tx
	if !staging {
		operation, directory = "readback", root+"/Plugins"
	}
	run := r.run
	if bulk, ok := r.(bundleRunner); ok {
		run = bulk.runBundle
	}
	received, err := run(tx+"/"+fileOpsName+" "+operation+" "+directory, input.Bytes(), limit)
	if err != nil {
		return fmt.Errorf("menu %s failed: %w", operation, err)
	}
	for _, file := range files {
		header = fmt.Appendf(header[:0], "%d %o\n", len(file.data), file.mode)
		size := len(header) + len(file.data)
		if len(received) >= size && bytes.Equal(received[:len(header)], header) &&
			bytes.Equal(received[len(header):size], file.data) {
			received = received[size:]
			continue
		}
		if staging {
			return fmt.Errorf("upload verification failed for %s", file.name)
		}
		return fmt.Errorf("published file differs from staged data: %s/%s", file.menu, file.name)
	}
	if len(received) != 0 {
		return fmt.Errorf("unexpected data after menu %s", operation)
	}
	return nil
}
