package main

import (
	"archive/zip"
	"bytes"
	"debug/elf"
	"encoding/binary"
	"encoding/json"
	"errors"
	"io"
	"os"
	"path/filepath"
	"reflect"
	"slices"
	"strings"
	"testing"
)

type firmwareFixture struct{ t *testing.T }

// testLibrary is a minimal ELF shared object, with no section tables or private fixtures.
func testLibrary(machine elf.Machine) []byte {
	header := make([]byte, 52)
	copy(header, []byte{0x7f, 'E', 'L', 'F', 1, 1, 1})
	binary.LittleEndian.PutUint16(header[16:], 3)
	binary.LittleEndian.PutUint16(header[18:], uint16(machine))
	binary.LittleEndian.PutUint32(header[20:], 1)
	binary.LittleEndian.PutUint16(header[40:], 52)
	return header
}

func (f firmwareFixture) run(cmd string, _ []byte, _ int) ([]byte, error) {
	switch cmd {
	case "uname -a":
		return []byte("QNX hu-omap 6.5.0 2010/07/09 armle\n"), nil
	case "/opt/sys/bin/LayerManagerControl get screen 0":
		return []byte("resolution: x = 1280, y = 480"), nil
	case "cat /opt/sys/etc/nbt_version.txt":
		return []byte("NBTevo_N18032I\n"), nil
	case "cat /opt/hmi/ID5/version.txt":
		return []byte("NBTevo_ID5_1803_Release ID5_1803-510-1749I Build 66\n"), nil
	case "cat /opt/hmi/ID5/lib/libAppFramework.A.so", "cat /opt/hmi/ID5/lib/libCoreFramework.A.so":
		if folder := os.Getenv("TRIO_TEST_FRAMEWORKS"); folder != "" {
			return os.ReadFile(filepath.Join(folder, filepath.Base(cmd)))
		}
		return testLibrary(elf.EM_ARM), nil
	default:
		f.t.Fatalf("unexpected collection command %q", cmd)
		return nil, nil
	}
}

func TestBundleContents(t *testing.T) {
	for _, raw := range []bool{false, true} {
		got, err := collect(firmwareFixture{t}, "NBTevo_N18032I", raw)
		if err != nil {
			t.Fatal(err)
		}
		z, err := zip.NewReader(bytes.NewReader(got.Data), int64(len(got.Data)))
		if err != nil {
			t.Fatal(err)
		}
		var names []string
		for _, f := range z.File {
			names = append(names, f.Name)
		}
		want := []string{"compatibility.json"}
		if raw {
			want = append(want, "frameworks/libAppFramework.A.so", "frameworks/libCoreFramework.A.so")
		}
		if !reflect.DeepEqual(names, want) {
			t.Fatalf("got %v, want %v", names, want)
		}
	}
	if _, err := collect(firmwareFixture{t}, "NBTevo_Y24073J", false); err == nil {
		t.Fatal("accepted conflicting firmware")
	}
}

// olderUnit has no ID5 folder, like an NBT Evo with ID4 or an original NBT. A command without an answer fails.
type olderUnit map[string]string

func (r olderUnit) run(cmd string, _ []byte, _ int) ([]byte, error) {
	if strings.HasPrefix(cmd, "for d in ") {
		cmd = "folders"
	}
	if answer, ok := r[cmd]; ok {
		return []byte(answer), nil
	}
	return nil, errors.New("exit status 1")
}

func TestCollectsHeadUnitsWithoutID5(t *testing.T) {
	const evo, original = "QNX hu-omap 6.5.0 2015/12/01 armle\n", "QNX head-unit 6.5.0 2010/07/09 x86pc x86\n"
	arm, x86 := string(testLibrary(elf.EM_ARM)), string(testLibrary(elf.EM_386))
	for _, test := range []struct {
		name, code, root, architecture string
		unit                           olderUnit
	}{
		{"ID4", "NBTevo_E17235A", "/opt/hmi/ID4", "armle", olderUnit{
			"uname -a": evo, "cat /opt/sys/etc/nbt_version.txt": "NBTevo_E17235A\n", "folders": "/opt/hmi/ID4\n",
			"cat /opt/hmi/ID4/lib/libAppFramework.A.so": arm, "cat /opt/hmi/ID4/lib/libCoreFramework.A.so": arm}},
		{"split ID4", "NBTevo_E17235A", "/net/hu-omap/fs/sda0/opt/hmi/ID4", "armle", olderUnit{
			"uname -a": strings.Replace(evo, "hu-omap", "hu-jacinto", 1), "cat /etc/nbt_version.txt": "NBTevo_E17235A\n",
			"folders": "/net/hu-omap/fs/sda0/opt/hmi/ID4\n",
			"cat /net/hu-omap/fs/sda0/opt/hmi/ID4/lib/libAppFramework.A.so":  arm,
			"cat /net/hu-omap/fs/sda0/opt/hmi/ID4/lib/libCoreFramework.A.so": arm}},
		{"original NBT", "NBT_O16255A", "/opt/hmi", "x86", olderUnit{
			"uname -a": original, "folders": "/opt/hmi/lib\n",
			"cat /opt/hmi/lib/libAppFramework.A.so": x86, "cat /opt/hmi/lib/libCoreFramework.A.so": x86}},
	} {
		t.Run(test.name, func(t *testing.T) {
			got, err := collect(test.unit, test.code, false)
			if err != nil {
				t.Fatal(err)
			}
			z, err := zip.NewReader(bytes.NewReader(got.Data), int64(len(got.Data)))
			if err != nil {
				t.Fatal(err)
			}
			file, err := z.Open("compatibility.json")
			if err != nil {
				t.Fatal(err)
			}
			raw, err := io.ReadAll(file)
			if err != nil {
				t.Fatal(err)
			}
			var report struct {
				Firmware, Architecture string
				HMIRoot                string    `json:"hmi_root"`
				HMIFolders             []string  `json:"hmi_folders"`
				Libraries              []library `json:"framework_libraries"`
			}
			if err := json.Unmarshal(raw, &report); err != nil {
				t.Fatal(err)
			}
			if report.Firmware != test.code || report.Architecture != test.architecture || report.HMIRoot != test.root ||
				!slices.Equal(report.HMIFolders, strings.Fields(test.unit["folders"])) || len(report.Libraries) != 2 {
				t.Fatalf("%s", raw)
			}
		})
	}
	for _, test := range []struct {
		unit olderUnit
		want string
	}{
		{olderUnit{"uname -a": "Linux hu-entrynav 4.1 armv7l\n"}, "did not identify as a QNX head unit"},
		{olderUnit{"uname -a": evo, "folders": "/opt/hmi/ID7\n"}, "HMI folders: /opt/hmi/ID7"},
		{olderUnit{"uname -a": evo}, "HMI folders: none reported"},
		// Files for another processor are not the head unit's frameworks.
		{olderUnit{"uname -a": evo, "cat /opt/hmi/lib/libAppFramework.A.so": x86, "cat /opt/hmi/lib/libCoreFramework.A.so": x86},
			"could not read both framework libraries"},
	} {
		if _, err := collect(test.unit, "NBTevo_E17235A", false); err == nil || !strings.Contains(err.Error(), test.want) {
			t.Errorf("want %q: %v", test.want, err)
		}
	}
}

func TestFirmwareNames(t *testing.T) {
	for text, want := range map[string]string{
		"NBTevo_e17235a\n": "NBTevo_E17235A", "NBT_O16255A": "NBT_O16255A", "nbt_l15184a": "NBT_L15184A",
		"NBTevo_ID5_1803_Release": "", "NBT_O1625": "", "XNBT_O16255A": "",
	} {
		if got := firmwareName(text); got != want {
			t.Errorf("%q: got %q, want %q", text, got, want)
		}
	}
}
