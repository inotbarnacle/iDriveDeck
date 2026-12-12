package main

import "testing"

type measuredInstall struct {
	remoteRunner
	calls, sent, received int
}

func (m *measuredInstall) run(command string, input []byte, limit int) ([]byte, error) {
	m.calls++
	m.sent += len(input)
	output, err := m.remoteRunner.run(command, input, limit)
	m.received += len(output)
	return output, err
}

func BenchmarkInstallFullScreen(b *testing.B) {
	for i := 0; i < b.N; i++ {
		r := &measuredInstall{remoteRunner: shellFixture{dir: b.TempDir()}}
		if _, err := install(r, "169.254.21.3", panel{1280, 480}, false, fullscreenApps...); err != nil {
			b.Fatal(err)
		}
		b.ReportMetric(float64(r.calls), "remote-calls/op")
		b.ReportMetric(float64(r.sent), "bytes-sent/op")
		b.ReportMetric(float64(r.received), "bytes-received/op")
	}
}
