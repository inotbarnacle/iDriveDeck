package main

import (
	"bytes"
	"testing"
)

func TestWiredPCMInstallRefreshAndRemoval(t *testing.T) {
	for _, nl := range []string{"\n", "\r\n"} {
		base := []byte("[Audio]" + nl + "FormatSupport=Stream:MainAudio;Format:AAC;" + nl + "[Other]" + nl + "Custom=1" + nl)
		first, err := wiredAudio(base, false)
		if err != nil || bytes.Equal(first, base) || !bytes.Contains(first, []byte("Type:media;Format:PCM;")) {
			t.Fatalf("missing media format: %v", err)
		}
		again, err := wiredAudio(first, false)
		if err != nil || !bytes.Equal(first, again) {
			t.Fatal("repeated install changed the file", err)
		}
		restored, err := wiredAudio(again, true)
		if err != nil || !bytes.Equal(restored, base) {
			t.Fatal("uninstall changed factory formats", err)
		}
	}
	existing := []byte("[Audio]\nFormatSupport=Stream:MainAudio;Type:media;Format:PCM;SR:48000\n")
	for _, remove := range []bool{false, true} {
		got, err := wiredAudio(existing, remove)
		if err != nil || !bytes.Equal(got, existing) {
			t.Fatal("changed an existing PCM setup", err)
		}
	}
	if _, err := wiredAudio([]byte("[Other]\n"), false); err == nil {
		t.Fatal("accepted a missing factory Audio section")
	}
}
