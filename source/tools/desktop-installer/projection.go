package main

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"strings"
	"time"
)

const androidID = "com.github.sq00ky.android-auto"
const androidPackage = androidID + "-1.9.131.nbtpkg"
const androidURL = "https://github.com/Sq00ky/Supra-iDrive6-Android-Auto/releases/download/v1.9.131/" + androidPackage
const androidDigest = "b221e99800da8c00d3e763b1f8daf191d7200917aa3d885cc3f8d1176c6ecf9c"

func projectionDownload(url, hash string, limit int64) ([]byte, error) {
	client := http.Client{Timeout: 60 * time.Second}
	response, err := client.Get(url)
	if err != nil {
		return nil, err
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("package download returned %s", response.Status)
	}
	data, err := io.ReadAll(io.LimitReader(response.Body, limit+1))
	if err != nil {
		return nil, err
	}
	if int64(len(data)) > limit || digest(data) != hash {
		return nil, errors.New("downloaded package did not match the release checksum")
	}
	return data, nil
}

func performAndroidUSB(r remoteRunner, preview bool) (string, error) {
	const base = "/var/opt/nbtapp/agent/"
	raw, err := r.run("cat "+base+"current", nil, 64)
	version := strings.TrimSpace(string(raw))
	if err != nil || version == "" || strings.Trim(version, "0123456789.") != "" || strings.Contains(version, "..") {
		return "", errors.New("Start the NBTApps agent in iDrive, or use the standalone Android Auto installer linked in Phone projection.")
	}
	ctl := base + version + "/nbtctl"
	if _, err := r.run(ctl+" info", nil, 8192); err != nil {
		return "", fmt.Errorf("start the NBTApps agent in iDrive and retry: %w", err)
	}
	data, err := projectionDownload(androidURL, androidDigest, 2<<20)
	if err != nil {
		return "", err
	}
	var nonce [8]byte
	if _, err := rand.Read(nonce[:]); err != nil {
		return "", err
	}
	stage := "/fs/sda1/opt/id6apps-android-" + hex.EncodeToString(nonce[:])
	return stageAndroidUSB(r, ctl, stage, data, preview)
}

func stageAndroidUSB(r remoteRunner, ctl, stage string, data []byte, preview bool) (string, error) {
	if _, err := r.run("umask 077; mkdir "+stage, nil, 512); err != nil {
		return "", err
	}
	pkg := stage + "/" + androidPackage
	defer r.run("rm -f "+pkg+"; rmdir "+stage, nil, 512)
	if _, err := r.run("umask 077; cat > "+pkg, data, 512); err != nil {
		return "", err
	}
	// The agent verifies the signed manifest and hashes, owns the transaction,
	// and retains its configuration and rollback history across updates.
	args := " --from " + stage + " " + androidID + "@1.9.131"
	plan, err := r.run(ctl+" plan"+args, nil, 32<<10)
	if err != nil {
		return "", fmt.Errorf("Android Auto package check failed: %w\n%s", err, plan)
	}
	if preview {
		return string(plan), nil
	}
	out, err := r.run(ctl+" install"+args, nil, 32<<10)
	if err != nil {
		return "", fmt.Errorf("Android Auto installation: %w\n%s", err, out)
	}
	if _, err := r.run(ctl+" set "+androidID+" NBT_USB true", nil, 8192); err != nil {
		return "", fmt.Errorf("Android Auto installed. Select Android Auto over USB in its settings to enable wired mode. %w", err)
	}
	return "Android Auto installed with USB mode enabled. Restart iDrive, open Android Auto under Media/Radio, then connect your phone by USB.", nil
}
