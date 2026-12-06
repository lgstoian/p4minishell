// SPDX-FileCopyrightText: 2026 Stoian Alexandru
// SPDX-License-Identifier: MIT
// Project-authored offline fixture for the audio.pcm contract. One mixer, one
// codec task: audio.pcm(rate, samples) feeds the same stream used by audio.play.
var rate = 44100;
var samples = [0, 500, 1000, 1500, 2000];
var ok = audio.pcm(rate, samples);
console.log("audio.pcm accepted=" + ok + " frames=" + samples.length);
