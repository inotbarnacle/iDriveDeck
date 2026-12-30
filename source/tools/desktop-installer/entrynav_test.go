package main

import (
	"bytes"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

type entryTestRunner struct {
	calls       []string
	fail        string
	report      string // what setup.sh says while it installs an app
	archive     []byte
	framebuffer string
	drmMode     string
}

func (r *entryTestRunner) run(cmd string, input []byte, limit int) ([]byte, error) {
	r.calls = append(r.calls, cmd)
	if strings.HasPrefix(cmd, "umask 077; set -C; cat > ") {
		r.archive = bytes.Clone(input)
	}
	if strings.HasPrefix(cmd, "cat /opt/hmi/lib/") {
		return []byte(cmd), nil
	}
	if strings.HasPrefix(cmd, "fbset -s") {
		return []byte(r.framebuffer), nil
	}
	if strings.HasPrefix(cmd, "cat /sys/class/drm/") {
		return []byte(r.drmMode), nil
	}
	if r.fail != "" && strings.Contains(cmd, r.fail) {
		return []byte("framework differs"), errors.New("check failed")
	}
	if strings.HasSuffix(cmd, "sh setup.sh install") {
		return []byte(r.report), nil
	}
	return nil, nil
}

func TestEntryNavFitsDetectedIntermediateDisplay(t *testing.T) {
	r := &entryTestRunner{framebuffer: "mode \"1024x600\"\n    geometry 1024 600 1024 1200 32\nendmode\n"}
	out, err := entryNav(r, request{CheckOnly: true}, entryMenus[:1], []byte("Linux hu-entrynav 4.1 armv7l"))
	if err != nil || !strings.Contains(out.Message, "1024 × 600 (detected)") {
		t.Fatalf("automatic display: %v, %s", err, out.Message)
	}
	base, err := bundled.ReadFile("payload/entrynav/boostdeck-" + entryRelease + "-armhf.tar")
	if err != nil || bytes.Equal(base, r.archive) {
		t.Fatalf("adaptive payload: %v", err)
	}
}

func TestEntryNavCompactDisplayUsesMeasuredViewport(t *testing.T) {
	r := &entryTestRunner{}
	out, err := entryNav(r, request{CheckOnly: true, DisplayResolution: "800x480"}, entryMenus[:1], []byte("Linux hu-entrynav 4.1 armv7l"))
	if err != nil || !strings.Contains(out.Message, "800 × 480") {
		t.Fatalf("compact check: %v, %s", err, out.Message)
	}
	base, err := bundled.ReadFile("payload/entrynav/boostdeck-" + entryRelease + "-armhf.tar")
	if err != nil {
		t.Fatal(err)
	}
	want, err := fitEntryArchive(base, panel{800, 480})
	if err != nil || !bytes.Equal(want, r.archive) {
		t.Fatalf("wrong archive staged: %v", err)
	}
}

func TestEntryNavDetectsDRMNativePanel(t *testing.T) {
	r := &entryTestRunner{drmMode: "1440x540\n"}
	out, err := entryNav(r, request{CheckOnly: true}, entryMenus[:1], []byte("Linux hu-entrynav 4.1 armv7l"))
	if err != nil || !strings.Contains(out.Message, "1440 × 540 (detected)") {
		t.Fatalf("DRM display: %v, %s", err, out.Message)
	}
}

func TestEntryNavViewport(t *testing.T) {
	for _, test := range []struct {
		panel       panel
		width, x, y int
	}{
		{panel{800, 480}, 776, 0, 90},
		{panel{1280, 480}, 1260, 0, 0},
		{panel{1440, 540}, 1420, 0, 0},
	} {
		width, x, y := entryViewport(test.panel)
		if width != test.width || x != test.x || y != test.y {
			t.Errorf("%s: got width=%d, x=%d, y=%d", test.panel, width, x, y)
		}
	}
}

func TestEntryNavChecksBeforeInstalling(t *testing.T) {
	selected, err := selectEntryMenus([]string{"BoostDeck", "ShiftDeck"})
	if err != nil {
		t.Fatal(err)
	}
	for _, tc := range []struct {
		fail  string
		check bool
		want  int
	}{
		{"shiftdeck-" + entryRelease + " && ENTRYNAV_EARLY_BETA=1 sh setup.sh check", false, 0},
		{"", true, 0}, {"", false, 2},
	} {
		r := &entryTestRunner{fail: tc.fail}
		_, err := entryNav(r, request{CheckOnly: tc.check}, selected, []byte("Linux hu-entrynav 4.1 armv7l"))
		if (err != nil) != (tc.fail != "") {
			t.Fatalf("entryNav returned %v", err)
		}
		got := strings.Count(strings.Join(r.calls, "\n"), "sh setup.sh install")
		if got != tc.want {
			t.Fatalf("ran %d install commands rather than %d", got, tc.want)
		}
		if tc.want > 0 {
			joined := strings.Join(r.calls, "\n")
			if strings.LastIndex(joined, "setup.sh check") > strings.Index(joined, "setup.sh install") {
				t.Fatal("installed before all checks completed")
			}
		}
		if !strings.HasPrefix(r.calls[len(r.calls)-1], "rm -r /tmp/id6apps-") {
			t.Fatal("missing staging cleanup")
		}
	}
}

func TestEntryNavTellsHowTheMenusReachTheCar(t *testing.T) {
	const saved, still, none, most = "Gateway 169.254.21.3 answers. Saved for the apps.\n", "Gateway 169.254.21.3 still answers.\n",
		"No gateway answered. Is the ignition on?\n", "The engine computer answers over MOST: BoostDeck uses that.\n"
	for report, want := range map[string]string{
		saved:        ". The diagnostic gateway answered. Restart",
		still + most: "gateway answered, and so did the engine computer over MOST.",
		none + most:  "gateway did not answer, but the engine computer did over MOST.",
		none:         "gateway did not answer. Is the ignition on?",
	} {
		out, err := entryNav(&entryTestRunner{report: report}, request{}, entryMenus[:1], []byte("Linux hu-entrynav 4.1 armv7l"))
		if err != nil || !strings.Contains(out.Message, want) {
			t.Errorf("%q: %v, %s", report, err, out.Message)
		}
	}
	script, err := os.ReadFile("../../entrynav/install/setup.sh")
	if err != nil {
		t.Fatal(err)
	}
	for _, phrase := range []string{"Saved for the apps.", "still answers.", "answers over MOST"} {
		if !bytes.Contains(script, []byte(phrase)) {
			t.Errorf("setup.sh no longer says %q", phrase)
		}
	}
}

func TestEntryNavRejectsWrongPlatformAndUnavailableMenus(t *testing.T) {
	if _, err := selectEntryMenus([]string{"UnlistedMenu"}); err == nil {
		t.Fatal("accepted an unavailable app")
	}
	r := &entryTestRunner{}
	if _, err := entryNav(r, request{}, entryMenus, []byte("QNX hu-omap 6.5.0 armle")); err == nil || len(r.calls) != 0 {
		t.Fatalf("QNX target was not rejected before staging: %v, %v", err, r.calls)
	}
}

func TestStageEntireFullscreenBundle(t *testing.T) {
	menus := append(append([]plugin{}, fullscreenApps...), fullscreenCompanions...)
	for _, display := range []panel{{800, 480}, {960, 480}, {1280, 480}, {1440, 540}, {1920, 720}} {
		tag := fmt.Sprintf("%dx%d", display.width, display.height)
		t.Run(tag, func(t *testing.T) {
			dir := t.TempDir()
			if _, err := install(shellFixture{dir: dir}, "169.254.21.3", display, false, menus...); err != nil {
				t.Fatal(err)
			}
			for _, app := range menus {
				target := filepath.Join(dir, "Plugins", app.name)
				if _, err := os.Stat(filepath.Join(target, app.name+".manifest")); err != nil {
					t.Fatal(err)
				}
				bundledPath := "payload/" + app.name + "/" + app.name + ".xml"
				if display.compact() {
					bundledPath = "payload/layouts/" + tag + "/" + app.name + ".xml"
				}
				want, err := bundled.ReadFile(bundledPath)
				if err != nil {
					t.Fatal(err)
				}
				got, err := os.ReadFile(filepath.Join(target, app.name+".xml"))
				if err != nil || !bytes.Equal(got, want) {
					t.Fatalf("%s installed the wrong layout: %v", app.name, err)
				}
			}
			for name, want := range map[string]string{
				"panel.txt":       tag + "\n",
				"screen-size.txt": fmt.Sprintf("%d %d\n", display.width, display.height),
			} {
				got, err := os.ReadFile(filepath.Join(dir, "Plugins", "ID6LibraryLab", name))
				if err != nil || string(got) != want {
					t.Fatalf("%s = %q, want %q (error %v)", name, got, want, err)
				}
			}
			for _, name := range []string{"HudTest", "ID6AirPlayLab"} {
				if _, err := os.Stat(filepath.Join(dir, "Plugins", name)); !os.IsNotExist(err) {
					t.Fatalf("unexpected removed app %s: %v", name, err)
				}
			}
		})
	}
}
