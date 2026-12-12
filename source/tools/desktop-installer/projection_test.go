package main

import (
	"archive/zip"
	"bytes"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestProjectionModelSelection(t *testing.T) {
	for _, in := range []request{
		{Platform: "unlisted", Apps: []string{"BoostDeck"}}, {Platform: "unlisted", Projection: "carplay-hud"},
		{Platform: "entry", EntryNav: true, Projection: "android-usb"}, {Platform: "nbt", Projection: "unlisted"},
		{Platform: "nbt", Projection: "android-usb", Apps: []string{"HudTest"}}, {Platform: "nbt", Projection: "other-projection"},
	} {
		result := perform(in)
		if result.State != "" || result.Message == "" {
			t.Fatalf("accepted incompatible selection: %+v", in)
		}
	}
}

type agentFixture struct {
	commands []string
	deny     string
}

func (f *agentFixture) run(cmd string, _ []byte, _ int) ([]byte, error) {
	f.commands = append(f.commands, cmd)
	if f.deny != "" && strings.Contains(cmd, f.deny) {
		return nil, errors.New("agent refused")
	}
	return []byte("ok"), nil
}
func TestAndroidUSBPlanInstallAndSetting(t *testing.T) {
	for _, tc := range []struct {
		preview          bool
		deny             string
		install, setting bool
	}{
		{true, "", false, false}, {false, " plan ", false, false}, {false, " install ", true, false}, {false, " set ", true, true}, {false, "", true, true},
	} {
		f := &agentFixture{deny: tc.deny}
		_, err := stageAndroidUSB(f, "/agent/nbtctl", "/stage", []byte("signed archive"), tc.preview)
		got := strings.Join(f.commands, "\n")
		if (err != nil) != (tc.deny != "") || strings.Contains(got, " install ") != tc.install || strings.Contains(got, " NBT_USB true") != tc.setting || !strings.HasSuffix(got, "; rmdir /stage") {
			t.Fatal(tc, err, got)
		}
	}
}
func TestLocalizedCarPlayTitle(t *testing.T) {
	var data bytes.Buffer
	w := zip.NewWriter(&data)
	f, _ := w.Create("en-US.txt")
	io.WriteString(f, "100000=English\r\n1=Settings\r\n11=Turn\r\n")
	w.Close()
	b, err := carPlayMenuTitle(data.Bytes())
	if err != nil {
		t.Fatal(err)
	}
	z, err := zip.NewReader(bytes.NewReader(b), int64(len(b)))
	if err != nil {
		t.Fatal(err)
	}
	fin, err := z.Open("en-US.txt")
	if err != nil {
		t.Fatal(err)
	}
	defer fin.Close()
	content, err := io.ReadAll(fin)
	if err != nil || string(content) != "100000=English\r\n1=CarPlayDeck\r\n11=Turn\r\n" {
		t.Fatal(string(content), err)
	}
}

func TestProjectionReleaseFixtures(t *testing.T) {
	dir := os.Getenv("ID6_PROJECTION_FIXTURES")
	if dir == "" {
		t.Skip("set ID6_PROJECTION_FIXTURES to run with downloaded releases")
	}
	data, err := os.ReadFile(filepath.Join(dir, "nbtevo-carplay-advanced.zip"))
	if err != nil {
		t.Fatal(err)
	}
	files, err := readCarPlayPayload(data)
	if err != nil {
		t.Fatal(err)
	}
	if len(files) != len(carPlayHUDFiles)+1 {
		t.Fatal("incomplete HUD release")
	}
	xml := string(files["plugin/CarPlayMenu-hud.xml"])
	for _, s := range []string{`insertStateID="20"`, `insertAfterFocusID="8195"`, `text="CarPlayDeck"`} {
		if !strings.Contains(xml, s) {
			t.Fatal(s)
		}
	}
	trans := files["plugin/CarPlayMenu_ALL_Texts.zip"]
	langs, err := zip.NewReader(bytes.NewReader(trans), int64(len(trans)))
	if err != nil {
		t.Fatal(err)
	}
	for _, f := range langs.File {
		r, err := f.Open()
		if err != nil {
			t.Fatal(err)
		}
		content, err := io.ReadAll(r)
		r.Close()
		if err != nil || string(carPlayTitle.Find(content)) != "1=CarPlayDeck" {
			t.Fatal(f.Name, err)
		}
	}
	pkg, err := os.ReadFile(filepath.Join(dir, androidPackage))
	if err != nil || digest(pkg) != androidDigest {
		t.Fatal("Evo package", err)
	}
}
