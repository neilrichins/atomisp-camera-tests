// SPDX-License-Identifier: GPL-2.0-only
import { closeSync, fstatSync, openSync, readSync } from 'node:fs';

const frameWidth = 640;
const frameHeight = 480;
const frame = Buffer.alloc(frameWidth * frameHeight * 2);
const channelNames = ['greenRedRow', 'red', 'blue', 'greenBlueRow'];
const [file, ...coordinates] = process.argv.slice(2);
const [x, y, width, height] = coordinates.map(Number);
const validCoordinates = coordinates.length === 4 && coordinates.every(value =>
    /^\d+$/.test(value) && Number.isSafeInteger(Number(value)) && Number(value) % 2 === 0);

try {
    if (!file || !validCoordinates || !width || !height ||
        x + width > frameWidth || y + height > frameHeight) {
        throw new Error('Usage: node measure-ba10-patch.mjs CAPTURE X Y WIDTH HEIGHT (even values within 640 × 480)');
    }

    const fd = openSync(file, 'r');
    const histograms = channelNames.map(() => new Float64Array(1024));
    const summaries = channelNames.map(() => ({ sum: 0, minFrameMean: Infinity, maxFrameMean: 0 }));
    let frames;
    try {
        const { size } = fstatSync(fd);
        frames = size / frame.length;
        if (!Number.isInteger(frames) || !frames) {
            throw new Error('Expected one or more complete 640 × 480 BA10 frames');
        }

        for (let index = 0; index < frames; index++) {
            let bytesRead = 0;
            while (bytesRead < frame.length) {
                const count = readSync(fd, frame, bytesRead, frame.length - bytesRead, null);
                if (!count) throw new Error('Capture ended mid-frame');
                bytesRead += count;
            }

            const sums = [0, 0, 0, 0];
            for (let row = y; row < y + height; row++) {
                for (let col = x; col < x + width; col++) {
                    // A GRBG tile has green/red on its first row and blue/green on its second.
                    const channel = (row % 2) * 2 + col % 2;
                    const value = frame.readUInt16LE((row * frameWidth + col) * 2);
                    if (value > 1023) throw new Error('Patch sample exceeds the 10-bit Bayer range');
                    histograms[channel][value]++;
                    sums[channel] += value;
                }
            }

            summaries.forEach((summary, channel) => {
                const mean = sums[channel] / (width * height / 4);
                summary.sum += sums[channel];
                summary.minFrameMean = Math.min(summary.minFrameMean, mean);
                summary.maxFrameMean = Math.max(summary.maxFrameMean, mean);
            });
        }
    } finally {
        closeSync(fd);
    }

    const samples = frames * width * height / 4;
    const channels = Object.fromEntries(channelNames.map((name, channel) => {
        const histogram = histograms[channel];
        const { sum, minFrameMean, maxFrameMean } = summaries[channel];
        let cumulative = 0;
        const p99 = histogram.findIndex(count => (cumulative += count) >= Math.ceil(samples * 0.99));
        return [name, {
            mean: sum / samples,
            minFrameMean,
            maxFrameMean,
            p99,
            clippedSamples: histogram[1023],
            samples,
        }];
    }));
    console.log(JSON.stringify({ frames, patch: { x, y, width, height }, channels }, null, 2));
} catch (error) {
    console.error(error.message);
    process.exitCode = 1;
}
