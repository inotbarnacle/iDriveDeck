package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

const evoKernel = "QNX hu-omap 6.5.0 2015/12/01 TI-OMAP5432-uEVM armle\n"

func TestWrongHeadUnitNamesTheOneThatAnswered(t *testing.T) {
	for _, test := range []struct {
		kernel   string
		entryNav bool
		want     string
	}{
		{"QNX head-unit 6.5.0 2010/07/09-14:44:03EDT x86pc x86\n", false, "original NBT"},
		{"QNX head-unit 6.5.0 2010/07/09-14:44:03EDT x86pc x86\n", true, "original NBT"},
		{evoKernel, true, "Choose NBT Evo"},
		{"Linux hu-entrynav 4.1 armv7l\n", false, "Choose EntryNav2"},
		{"Linux desktop 6.18 x86_64 GNU/Linux\n", true, "requires an ARM Linux"},
		{"", true, "requires an ARM Linux"},
		{"", false, "must report QNX 6.5.0 ARM"},
		{"QNX hu-omap 6.6.0 TI-OMAP5432-uEVM armle\n", false, "must report QNX 6.5.0 ARM"},
	} {
		if got := wrongHeadUnit([]byte(test.kernel), test.entryNav); !strings.Contains(got, test.want) {
			t.Errorf("%q: %s", test.kernel, got)
		}
	}
}

// evoWithFolders is an NBT Evo whose /opt/hmi is a local folder.
type evoWithFolders struct {
	hmi      string
	commands *[]string
}

func (r evoWithFolders) run(cmd string, _ []byte, _ int) ([]byte, error) {
	*r.commands = append(*r.commands, cmd)
	switch cmd {
	case "cat /opt/sys/etc/nbt_version.txt":
		return []byte("NBTevo_E17235A\n"), nil
	case "uname -a":
		return []byte(evoKernel), nil
	}
	return exec.Command("sh", "-c", "ls() { return 126; }\n"+strings.ReplaceAll(cmd, "/opt/hmi", r.hmi)).Output()
}

func TestInspectionNamesAnOlderInterface(t *testing.T) {
	input := vehicleInput{Head: "169.254.21.10", Gateway: "169.254.21.3"}
	for _, test := range []struct {
		name    string
		folders []string
		want    []string
	}{
		{"ID4", []string{"ID4/lib", "lib"}, []string{"no ID5 or ID6 interface", "NBTevo_E17235A", "/opt/hmi: ID4, lib."}},
		{"unreadable ID5", []string{"ID4", "ID5/lib"}, []string{"Could not read " + appFramework}},
		{"no folders", nil, []string{"Could not read " + appFramework}},
	} {
		t.Run(test.name, func(t *testing.T) {
			var commands []string
			unit := evoWithFolders{t.TempDir(), &commands}
			for _, folder := range test.folders {
				if err := os.MkdirAll(filepath.Join(unit.hmi, folder), 0o755); err != nil {
					t.Fatal(err)
				}
			}
			got := inspect(unit, input, checkGateway)
			for _, want := range test.want {
				if got.Ready || !strings.Contains(got.Result, want) {
					t.Errorf("missing %q: %+v", want, got)
				}
			}
			if last := commands[len(commands)-1]; last != listInterfaces {
				t.Errorf("continued after the framework check: %s", last)
			}
		})
	}
}
