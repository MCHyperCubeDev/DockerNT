package main

import (
	"encoding/binary"
	"io"
	"os"
	"sync/atomic"
	"time"

	"github.com/pion/webrtc/v4"
)

// A file for the page, on the only channel that there is then ("f", reliable and in order). It says how many bytes it has put away (u64),
// so that no more than `ahead` of them wait in its memory. The gateway says how many a second may go (files.py, Pace).

const (
	piece = 1 << 14 // bytes in a message: more is not sure to be taken by every browser
	ahead = 8 << 20
	queue = 1 << 19 // bytes that wait in the channel, to keep the line busy
)

var rate atomic.Uint64 // bytes a second

func sendFile(file *os.File, channel *webrtc.DataChannel, heard func()) {
	about, err := file.Stat()
	if err != nil {
		return
	}
	size := about.Size()
	var taken atomic.Int64
	more := make(chan struct{}, 1)
	wake := func() {
		select {
		case more <- struct{}{}:
		default:
		}
	}
	channel.OnMessage(func(m webrtc.DataChannelMessage) {
		if len(m.Data) == 8 {
			taken.Store(int64(binary.LittleEndian.Uint64(m.Data)))
			heard()
			wake()
		}
	})
	channel.SetBufferedAmountLowThreshold(queue / 2)
	channel.OnBufferedAmountLow(wake)
	closed := make(chan struct{})
	channel.OnClose(func() { close(closed) })
	channel.OnOpen(func() {
		go func() {
			buffer, free := make([]byte, piece), time.Now()
			for at := int64(0); at < size; {
				for channel.BufferedAmount() > queue || at-taken.Load() > ahead {
					select {
					case <-more:
					case <-closed:
						return
					}
				}
				n, err := file.ReadAt(buffer[:min(piece, size-at)], at)
				if n == 0 || err != nil && err != io.EOF {
					channel.Close() // it has become shorter: the page sees that something is missing
					return
				}
				if channel.Send(buffer[:n]) != nil {
					return
				}
				at += int64(n)
				if now := time.Now(); free.Before(now.Add(-50 * time.Millisecond)) { // what was not used is not made up for
					free = now.Add(-50 * time.Millisecond)
				}
				free = free.Add(time.Duration(float64(n) / float64(max(1, rate.Load())) * 1e9))
				if early := time.Until(free); early > 5*time.Millisecond {
					time.Sleep(early)
				}
			}
		}()
	})
}
