package main

import (
	"bytes"
	_ "embed"
	"errors"
	"fmt"
	"strings"
)

var wiredPlugin = plugin{"WiredCarPlay", "nbt_carplay", "245"}

//go:embed wired-audio.txt
var wiredAudioFormats string

const wiredINI = "/var/opt/conn/carplay/carplay.ini"
const wiredStart = "# iDriveDeck wired PCM begin"
const wiredEnd = "# iDriveDeck wired PCM end"

// Work within [Audio]. Preserve all unrelated sections and their original bytes.
func wiredAudio(original []byte, remove bool) ([]byte, error) {
	lines := strings.SplitAfter(string(original), "\n")
	last, start, end := -1, -1, -1
	inAudio, hasPCM := false, false
	nl := "\n"
	for i, line := range lines {
		value := strings.TrimSpace(line)
		if strings.HasPrefix(value, "[") {
			inAudio = strings.EqualFold(value, "[Audio]")
			if inAudio {
				last = i
				if strings.HasSuffix(line, "\r\n") {
					nl = "\r\n"
				}
			}
			continue
		}
		if !inAudio {
			continue
		}
		switch {
		case value == wiredStart:
			start = i
		case value == wiredEnd:
			end = i
		case strings.HasPrefix(value, "FormatSupport="):
			last = i
			if strings.Contains(value, "Format:PCM;") {
				hasPCM = true
			}
		}
	}
	if start >= 0 || end >= 0 {
		if start < 0 || end <= start {
			return nil, errors.New("the wired PCM section is incomplete")
		}
		expected := strings.ReplaceAll(strings.TrimSpace(wiredAudioFormats), "\n", nl) + nl
		if strings.Join(lines[start+1:end], "") != expected {
			return nil, errors.New("the wired PCM section was edited on the head unit")
		}
		if remove {
			return []byte(strings.Join(lines[:start], "") + strings.Join(lines[end+1:], "")), nil
		}
		return original, nil
	}
	if remove || hasPCM {
		return original, nil
	}
	if last < 0 {
		return nil, errors.New("the factory CarPlay configuration has no Audio section")
	}
	prefix := strings.Join(lines[:last+1], "")
	if !strings.HasSuffix(prefix, "\n") {
		prefix += nl
	}
	block := wiredStart + nl + strings.ReplaceAll(strings.TrimSpace(wiredAudioFormats), "\n", nl) + nl + wiredEnd + nl
	return []byte(prefix + block + strings.Join(lines[last+1:], "")), nil
}

func writeWiredAudio(r remoteRunner, original, next []byte) error {
	if bytes.Equal(original, next) {
		return nil
	}
	const stage = wiredINI + ".idrivedeck-txn"
	if _, err := r.run("umask 077; mkdir "+stage, nil, 1024); err != nil {
		return fmt.Errorf("could not stage the audio configuration: %w", err)
	}
	defer r.run("rm -f "+stage+"/before "+stage+"/after; rmdir "+stage, nil, 1024)
	if _, err := r.run("cp -p "+wiredINI+" "+stage+"/before && cp -p "+stage+"/before "+stage+"/after", nil, 1024); err != nil {
		return err
	}
	before, err := r.run("cat "+stage+"/before", nil, 1<<20)
	if err != nil || !bytes.Equal(before, original) {
		return errors.New("the factory audio configuration changed, retry the operation")
	}
	if _, err = r.run("cat > "+stage+"/after", next, 1024); err != nil {
		return err
	}
	got, err := r.run("cat "+stage+"/after", nil, len(next)+1)
	if err != nil || !bytes.Equal(got, next) {
		return errors.New("could not verify the staged PCM configuration")
	}
	_, err = r.run("diff "+stage+"/before "+wiredINI+" >/dev/null && { test -f "+wiredINI+".before-idrivedeck || cp -p "+stage+"/before "+wiredINI+".before-idrivedeck; } && mv -f "+stage+"/after "+wiredINI, nil, 1024)
	return err
}

func performWiredCarPlay(r remoteRunner, settings vehicleInput, checkOnly, remove bool) (string, error) {
	raw, err := r.run("cat "+wiredINI, nil, 1<<20)
	if err != nil {
		return "", fmt.Errorf("could not read the factory CarPlay receiver configuration. Wired CarPlay requires activated factory CarPlay: %w", err)
	}
	next, err := wiredAudio(raw, remove)
	if err != nil {
		return "", err
	}
	if remove {
		backup, _, err := uninstall(r, []plugin{wiredPlugin})
		if err != nil {
			return "", err
		}
		if err := writeWiredAudio(r, raw, next); err != nil {
			return "", fmt.Errorf("removed the menu; restoring its audio settings needs a retry: %w", err)
		}
		return "Removed Wired CarPlay and its added PCM formats. Restart iDrive. Menu backup: " + backup, nil
	}
	if _, err := r.run("test ! -f /var/opt/nbt-cp/autostart || test -f /var/opt/nbt-cp/disable", nil, 512); err != nil {
		return "", errors.New("An existing wired CarPlay service is enabled. Use that service, or turn it off before adding this USB receiver.")
	}
	result := inspect(r, settings, func(string, string) (string, error) { return "", nil })
	if !result.Ready {
		return "", errors.New(result.Result)
	}
	if checkOnly {
		if err := checkConnectors(r, wiredPlugin); err != nil {
			return "", err
		}
		return fmt.Sprintf("Found the factory receiver configuration and an available menu connector on %s (%s). Confirm that wireless factory CarPlay works with your iPhone before installing.", result.Version, result.Display), nil
	}
	backup, err := install(r, settings.Gateway, result.screen, false, wiredPlugin)
	if err != nil {
		return "", fmt.Errorf("wired CarPlay installation: %w (transaction %s)", err, backup)
	}
	if err = writeWiredAudio(r, raw, next); err != nil {
		return "", fmt.Errorf("installed the USB bridge; its PCM configuration needs a retry: %w", err)
	}
	return "Wired CarPlay installed. Restart iDrive to start the USB service. Turn off Wi-Fi in iPhone Settings and plug into the data USB port. If iDrive has stopped looking for your phone, select Apple CarPlay in Mobile devices. Menu backup: " + backup, nil
}
