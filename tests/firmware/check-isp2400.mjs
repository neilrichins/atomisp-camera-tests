#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-only

import { readFileSync } from 'node:fs';

// Offsets from the Linux 6.1 AtomISP ISP2400 firmware structs, checked against
// the x86-64 kernel build. All fields read here are little-endian 32-bit words.
const version = 'irci_stable_candrpv_0415_20150423_1753';
const fileHeaderSize = 72;
const descriptorSize = 1120;
const descriptorCount = 47;
const ddrWordSize = 32;
const dmemSize = 0x8000; // Bay Trail ISPMMADR 0x300000 through 0x307fff.
const dmemConfigSize = 24;
const descriptorFields = {
  type: 8,
  initDmem: 16,
  softwareState: 44,
  entry: 96,
  offset: 776,
  nameOffset: 792,
  size: 796,
  padding: 800,
  instructionCache: 804,
  instructionCacheSize: 808,
  instructionCachePadding: 812,
  text: 816,
  textSize: 820,
  textPadding: 824,
  data: 828,
  dataTarget: 832,
  dataSize: 836,
  dataPadding: 840,
  bssTarget: 844,
  bssSize: 848,
};

function requireCheck(condition, message) {
  if (!condition) throw new Error(message);
}

function inspect(firmware) {
  const word = (offset) => firmware.readUInt32LE(offset);
  const tableEnd = fileHeaderSize + descriptorCount * descriptorSize;
  requireCheck(firmware.length >= tableEnd, 'Truncated firmware header or descriptor table');
  requireCheck(firmware.subarray(0, version.length).equals(Buffer.from(version)) &&
    firmware[version.length] === 0, 'Unsupported firmware release');
  requireCheck(word(64) === descriptorCount && word(68) === fileHeaderSize,
    'Unexpected descriptor count or file header size');

  const payloadStart = word(fileHeaderSize + descriptorFields.offset);
  let previousEnd = tableEnd;
  let scalar;
  for (let index = 0; index < descriptorCount; index += 1) {
    const start = fileHeaderSize + index * descriptorSize;
    const blob = Object.fromEntries(Object.entries(descriptorFields)
      .map(([field, offset]) => [field, word(start + offset)]));
    const label = `Descriptor ${index}`;
    requireCheck(blob.type === (index === 0 ? 0 : 1), `${label}: unexpected firmware type`);
    requireCheck(blob.offset >= previousEnd && blob.offset % ddrWordSize === 0 &&
      blob.size > 0 && blob.offset + blob.size <= firmware.length,
    `${label}: invalid payload range or alignment`);
    requireCheck(blob.nameOffset >= tableEnd && blob.nameOffset < payloadStart &&
      firmware.subarray(blob.nameOffset, payloadStart).indexOf(0) > 0,
    `${label}: missing or unterminated program name`);
    // Some ISP descriptors list instruction-cache bytes after the text.
    requireCheck(blob.instructionCache + blob.instructionCacheSize <= blob.size &&
      blob.text + blob.textSize <= blob.size && blob.data + blob.dataSize <= blob.size,
    `${label}: section extends past its payload`);
    requireCheck(blob.padding === blob.instructionCachePadding + blob.textPadding + blob.dataPadding &&
      blob.size === blob.instructionCacheSize + blob.textSize + blob.dataSize + blob.padding,
    `${label}: inconsistent payload size or padding`);
    if (index === 0) scalar = blob;
    previousEnd = blob.offset + blob.size;
  }

  requireCheck(scalar.data % ddrWordSize === 0, 'Unaligned scalar processor data source');
  requireCheck(scalar.dataTarget + scalar.dataSize <= scalar.bssTarget &&
    scalar.bssTarget + scalar.bssSize <= dmemSize, 'Invalid scalar processor data or BSS destination');
  requireCheck(scalar.initDmem % 4 === 0 && scalar.softwareState % 4 === 0 &&
    scalar.initDmem + dmemConfigSize <= dmemSize && scalar.softwareState + 4 <= dmemSize,
  'Invalid scalar processor startup or software state address');

  return {
    release: version,
    descriptorCount,
    scalarProcessor: {
      payloadFileOffset: scalar.offset,
      payloadSize: scalar.size,
      dataOffsetInPayload: scalar.data,
      dataTargetInDmem: scalar.dataTarget,
      dataSize: scalar.dataSize,
      bssTargetInDmem: scalar.bssTarget,
      bssSize: scalar.bssSize,
      startupConfigInDmem: scalar.initDmem,
      softwareStateInDmem: scalar.softwareState,
      entry: scalar.entry,
    },
  };
}

if (process.argv.length !== 3) {
  console.error('Usage: node check-isp2400.mjs <shisp_2400b0_v21.bin>');
  process.exitCode = 2;
} else {
  try {
    const firmware = readFileSync(process.argv[2]);
    console.log(JSON.stringify(inspect(firmware), null, 2));
  } catch (error) {
    // Filesystem errors can contain private paths. Print a fixed message for them.
    console.error(error.code ? 'Could not read the firmware image' : error.message);
    process.exitCode = 1;
  }
}
