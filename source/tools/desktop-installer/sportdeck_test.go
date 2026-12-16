package main

import (
	"bytes"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestSportDeckReplacesPowerDeck(t *testing.T) {
	selection, err := choose([]string{"SportDeck"})
	if err != nil || len(selection) != 1 || selection[0].connector != "244" {
		t.Fatal(selection, err)
	}
	for _, remove := range []bool{false, true} {
		if _, err := selectMenus([]string{"PowerDeck"}, remove); err == nil {
			t.Fatal("The retired PowerDeck menu must not be offered")
		}
	}
	if strings.Contains(string(installerHTML()), "PowerDeck") {
		t.Fatal("The retired menu is still in the installer")
	}
	workers := selection[0].executables()
	if len(workers) != 2 || workers[0] != "sportdeck-collector-qnx" || workers[1] != "boostdeck-collector-qnx" {
		t.Fatal(workers)
	}
}

func TestSportDeckCompactLayoutKeepsLiveDashboardOnly(t *testing.T) {
	xml := []byte(`<pluginApps><pluginApp text="SportDeck"><hmiStates><hmiState id="100"><optionComponents><button id="460" action="160"/><button id="461" action="161"/><button id="463" action="163"/></optionComponents><components><label id="150" model="50"/></components></hmiState><hmiState id="111"><components><image id="4180" model="2499"/></components></hmiState></hmiStates></pluginApp></pluginApps>`)
	for _, mode := range []layoutFit{fitControls, fitHorizontal} {
		narrow := fitXML(xml, 720, mode)
		if bytes.Contains(narrow, []byte(`action="160"`)) || bytes.Contains(narrow, []byte(`action="161"`)) || bytes.Contains(narrow, []byte(`<image id="4180"`)) {
			t.Fatal("Wide-only recording or graph remains visible", string(narrow))
		}
		for _, want := range []string{`action="163"`, `label id="150"`, "require a wide display"} {
			if !bytes.Contains(narrow, []byte(want)) {
				t.Fatal(want, string(narrow))
			}
		}
	}
	if wide := fitXML(xml, wideLayoutWidth, fitControls); !bytes.Equal(wide, xml) {
		t.Fatal("The wide layout changed", string(wide))
	}
}

func TestSportDeckInstallPreservesSavedMeasurement(t *testing.T) {
	dir := t.TempDir()
	csv := []byte("elapsed_ms,rpm,torque_nm,power_kw\n0,3000,500,157.079633\n")
	if err := os.WriteFile(filepath.Join(dir, "PowerDeck.last.csv"), csv, 0600); err != nil {
		t.Fatal(err)
	}
	selection, _ := choose([]string{"SportDeck"})
	if _, err := install(shellFixture{dir: dir}, "169.254.21.3", panel{1280, 480}, false, selection...); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"SportDeck.manifest", "SportDeck.xml", "SportDeck_ALL_Images.zip", "libSportDeck.so", "sportdeck-collector-qnx", "boostdeck-collector-qnx"} {
		want, err := bundled.ReadFile("payload/SportDeck/" + name)
		if err != nil {
			t.Fatal(err)
		}
		got, err := os.ReadFile(filepath.Join(dir, "Plugins", "SportDeck", name))
		if err != nil || !bytes.Equal(got, want) {
			t.Fatalf("SportDeck payload differs: %s, %v", name, err)
		}
	}
	got, err := os.ReadFile(filepath.Join(dir, "PowerDeck.last.csv"))
	if err != nil || !bytes.Equal(got, csv) {
		t.Fatal("Saved measurement changed", err)
	}
}

func TestSportDeckInstallBacksUpOnlyLegacyPowerDeck(t *testing.T) {
	dir := t.TempDir()
	legacy := filepath.Join(dir, "Plugins", "PowerDeck")
	updates := filepath.Join(dir, "Plugins", "AppUpdates")
	for _, folder := range []string{legacy, updates} {
		if err := os.MkdirAll(folder, 0755); err != nil {
			t.Fatal(err)
		}
	}
	manifest := []byte(`<plugin><name>PowerDeck</name><config><autoStart>yes</autoStart><dependencies><pluginAppConnector><id>121</id></pluginAppConnector></dependencies></config></plugin>`)
	if err := os.WriteFile(filepath.Join(legacy, "PowerDeck.manifest"), manifest, 0644); err != nil {
		t.Fatal(err)
	}
	worker := []byte("old autostart worker")
	if err := os.WriteFile(filepath.Join(legacy, "boostdeck-collector-qnx"), worker, 0755); err != nil {
		t.Fatal(err)
	}
	appUpdates := []byte(`<plugin><name>AppUpdates</name><config><dependencies><pluginAppConnector><id>121</id></pluginAppConnector></dependencies></config></plugin>`)
	if err := os.WriteFile(filepath.Join(updates, "AppUpdates.manifest"), appUpdates, 0644); err != nil {
		t.Fatal(err)
	}
	csv := []byte("elapsed_ms,rpm,torque_nm,power_kw\n0,3000,500,157.079633\n")
	if err := os.WriteFile(filepath.Join(dir, "PowerDeck.last.csv"), csv, 0600); err != nil {
		t.Fatal(err)
	}
	runner := shellFixture{dir: dir}
	for _, name := range []string{"SportDeck", "ID6FullSportDeck"} {
		retired, err := replacedMenuBackups(runner, []plugin{{name: name}}, false)
		if err != nil || len(retired) != 1 || retired[0] != "PowerDeck:" {
			t.Fatal(name, retired, err)
		}
	}
	selected, _ := choose([]string{"SportDeck"})
	backup, err := install(runner, "169.254.21.3", panel{1280, 480}, false, selected...)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(legacy); !os.IsNotExist(err) {
		t.Fatal("Legacy autostart folder remains", err)
	}
	for name, want := range map[string][]byte{"PowerDeck.manifest": manifest, "boostdeck-collector-qnx": worker} {
		got, err := os.ReadFile(filepath.Join(dir, filepath.Base(backup), "old-PowerDeck", name))
		if err != nil || !bytes.Equal(got, want) {
			t.Fatal("Legacy backup differs", name, err)
		}
	}
	for path, want := range map[string][]byte{filepath.Join(updates, "AppUpdates.manifest"): appUpdates, filepath.Join(dir, "PowerDeck.last.csv"): csv} {
		got, err := os.ReadFile(path)
		if err != nil || !bytes.Equal(got, want) {
			t.Fatal("Unrelated updater or saved CSV changed", path, err)
		}
	}
}
