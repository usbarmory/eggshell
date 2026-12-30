// Copyright (c) The eggshell Authors. All Rights Reserved.
//
// Use of this source code is governed by the license
// that can be found in the LICENSE file.

package kernel

import (
	"encoding/binary"
	"time"
)

const (
	tfdTimerAbstime     = 1
	tfdTimerCancelOnSet = 2
	tfdMaxTime          = int64(1<<63 - 1)
)

// timerFD implements an anonymous, readable file descriptor backed by a
// kernel timer. Its state is protected by klock, including timer callbacks.
type timerFD struct {
	clockID  int
	timer    *time.Timer
	armed    bool
	wall     bool
	deadline int64
	interval int64
	count    uint64
}

// Relative timers run on the monotonic clock, even when the descriptor was
// created with CLOCK_REALTIME. Absolute realtime deadlines use wall time.
func (d *timerFD) now() int64 {
	if d.wall {
		return realtime()
	}

	return nanotime()
}

// cancel prevents a pending (including already queued) callback from
// changing the state of a disarmed, rearmed or closed descriptor.
func (d *timerFD) cancel() {
	if d.timer != nil {
		d.timer.Stop()
		d.timer = nil
	}
}

// refresh accounts for all expirations up to now without firing one
// callback per elapsed period. The next deadline preserves the timer phase.
func (d *timerFD) refresh() {
	if !d.armed {
		return
	}

	now := d.now()

	if now < d.deadline {
		return
	}

	n := uint64(1)

	if d.interval == 0 {
		d.armed = false
	} else {
		elapsed := uint64(now) - uint64(d.deadline)
		period := uint64(d.interval)
		n += elapsed / period

		next := int64(period - elapsed%period)

		if now > tfdMaxTime-next {
			d.armed = false
		} else {
			d.deadline = now + next
		}
	}

	if n > ^uint64(0)-d.count {
		d.count = ^uint64(0)
	} else {
		d.count += n
	}
}

// schedule wakes blocked readers and pollers on the first expiration.
// While expirations are unread there is no need to run further callbacks:
// refresh accounts for missed periods when the descriptor is observed.
func (d *timerFD) schedule() {
	if !d.armed || d.count != 0 || d.timer != nil {
		return
	}

	now := d.now()
	delay := int64(0)

	if d.deadline > now {
		diff := uint64(d.deadline) - uint64(now)

		if diff > uint64(tfdMaxTime) {
			delay = tfdMaxTime
		} else {
			delay = int64(diff)
		}
	}

	var timer *time.Timer

	timer = time.AfterFunc(time.Duration(delay), func() {
		klock.Lock()
		defer klock.Unlock()

		if d.timer != timer {
			return
		}

		d.timer = nil
		d.refresh()

		if d.count != 0 {
			wakeAll()
		} else {
			// A callback may run before the clock reaches the deadline.
			d.schedule()
		}
	})

	d.timer = timer
}

// set replaces the current timer and clears previously unread expirations.
func (d *timerFD) set(interval, value int64, absolute bool) {
	d.cancel()
	d.armed = false
	d.count = 0
	d.interval = interval
	d.deadline = 0
	d.wall = absolute && d.clockID == CLOCK_REALTIME

	if value == 0 {
		return
	}

	d.armed = true

	now := d.now()

	if absolute {
		d.deadline = value
	} else {
		if now > tfdMaxTime-value {
			d.deadline = tfdMaxTime
		} else {
			d.deadline = now + value
		}
	}

	d.refresh()

	if d.count != 0 {
		wakeAll()
	} else {
		d.schedule()
	}
}

// state returns it_interval and the remaining relative it_value.
func (d *timerFD) state() (interval, value int64) {
	d.refresh()
	interval = d.interval

	if d.armed {
		now := d.now()

		if d.deadline > now {
			diff := uint64(d.deadline) - uint64(now)

			if diff > uint64(tfdMaxTime) {
				value = tfdMaxTime
			} else {
				value = int64(diff)
			}
		}
	}

	return interval, value
}

func (d *timerFD) Mode() uint32 {
	return S_IFREG | 0600
}

func (d *timerFD) Read(t *Task, f *File, buf []byte) (int, Errno) {
	if len(buf) < 8 {
		return 0, EINVAL
	}

	// A blocked read retains the open file description even if another
	// task closes its descriptor while klock is released by block.
	f.incref()
	defer f.decref()

	ready := func() bool {
		d.refresh()
		return d.count != 0
	}

	if !ready() {
		if f.nonblock() {
			return 0, EAGAIN
		}

		if err := t.block(ready, 0, true); err != 0 {
			return 0, err
		}
	}

	binary.LittleEndian.PutUint64(buf, d.count)

	d.cancel()
	d.count = 0
	d.schedule()

	return 8, 0
}

func (d *timerFD) Write(t *Task, f *File, buf []byte) (int, Errno) {
	return 0, EINVAL
}

func (d *timerFD) Poll(f *File) uint32 {
	d.refresh()

	if d.count != 0 {
		return POLLIN
	}

	return 0
}

func (d *timerFD) Close(f *File) {
	d.cancel()
	d.armed = false
	d.count = 0
}

// Linux's 64-bit struct itimerspec comprises two 16-byte timespecs:
// it_interval first, then it_value. Saturate valid large values at the
// representation limit instead of wrapping a signed nanosecond count.
func timerFDTimespec(buf []byte) (int64, Errno) {
	sec := int64(binary.LittleEndian.Uint64(buf[0:8]))
	nsec := int64(binary.LittleEndian.Uint64(buf[8:16]))

	if sec < 0 || nsec < 0 || nsec >= 1e9 {
		return 0, EINVAL
	}

	if sec > (tfdMaxTime-nsec)/1e9 {
		return tfdMaxTime, 0
	}

	return sec*1e9 + nsec, 0
}

func timerFDSpec(interval, value int64) []byte {
	buf := make([]byte, 32)
	copy(buf[0:16], timespec(interval))
	copy(buf[16:32], timespec(value))

	return buf
}

func getTimerFD(t *Task, fd int) (*timerFD, Errno) {
	f := t.proc.files.get(fd)

	if f == nil {
		return nil, EBADF
	}

	d, ok := f.ops.(*timerFD)

	if !ok {
		return nil, EINVAL
	}

	return d, 0
}

func registerTimerFDSyscalls() {
	reg(SYS_TIMERFD_CREATE, func(t *Task, a *[6]uint64) (uint64, Errno) {
		clockID := int(int32(a[0]))
		flags := uint32(a[1])

		switch clockID {
		case CLOCK_MONOTONIC, CLOCK_REALTIME, CLOCK_BOOTTIME:
		default:
			return fail(EINVAL)
		}

		if flags &^ uint32(O_CLOEXEC|O_NONBLOCK) != 0 {
			return fail(EINVAL)
		}

		d := &timerFD{clockID: clockID}
		f := newFile(d, nil, O_RDWR|(int(flags)&O_NONBLOCK), "anon_inode:[timerfd]")
		fd := t.proc.files.install(f, 0, flags&O_CLOEXEC != 0)
		f.decref()

		if fd < 0 {
			return fail(Errno(-fd))
		}

		return ok(fd)
	})

	reg(SYS_TIMERFD_SETTIME, func(t *Task, a *[6]uint64) (uint64, Errno) {
		flags := uint32(a[1])

		if flags &^ uint32(tfdTimerAbstime|tfdTimerCancelOnSet) != 0 {
			return fail(EINVAL)
		}

		d, err := getTimerFD(t, int(int32(a[0])))

		if err != 0 {
			return fail(err)
		}

		// Copy the input first: old_value may alias new_value.
		var buf [32]byte

		if err := t.proc.mm.copyIn(a[2], buf[:]); err != 0 {
			return fail(err)
		}

		interval, err := timerFDTimespec(buf[0:16])

		if err != 0 {
			return fail(err)
		}

		value, err := timerFDTimespec(buf[16:32])

		if err != 0 {
			return fail(err)
		}

		oldInterval, oldValue := d.state()

		// Eggshell currently has no guest clock_settime implementation.
		// CANCEL_ON_SET is accepted, but clock-change cancellation would
		// require a future wall-clock adjustment notification mechanism.
		absolute := flags&tfdTimerAbstime != 0
		d.set(interval, value, absolute)

		if a[3] != 0 {
			if err := t.proc.mm.copyOut(a[3], timerFDSpec(oldInterval, oldValue)); err != 0 {
				return fail(err)
			}
		}

		return ok(0)
	})

	reg(SYS_TIMERFD_GETTIME, func(t *Task, a *[6]uint64) (uint64, Errno) {
		d, err := getTimerFD(t, int(int32(a[0])))

		if err != 0 {
			return fail(err)
		}

		interval, value := d.state()

		if err := t.proc.mm.copyOut(a[1], timerFDSpec(interval, value)); err != 0 {
			return fail(err)
		}

		return ok(0)
	})
}
