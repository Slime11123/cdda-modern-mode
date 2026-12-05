// Developer-only GLB decompression. Install the pinned meshoptimizer package
// in a scratch directory and pass its node_modules directory as the first argument.
import { readFileSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const [modules, input, output] = process.argv.slice(2);
if (!modules || !input || !output) {
    throw new Error('Usage: node fp3d_decode_animation_buffers.mjs NODE_MODULES INPUT OUTPUT');
}
const require = createRequire(resolve(modules, '..', 'package.json'));
const { MeshoptDecoder } = await import(pathToFileURL(require.resolve('meshoptimizer')).href);
await MeshoptDecoder.ready;

const file = readFileSync(input);
const jsonLength = file.readUInt32LE(12);
const document = JSON.parse(file.subarray(20, 20 + jsonLength));
const originalData = file.subarray(28 + jsonLength);
let offset = 0;
const chunks = [];
for (const view of document.bufferViews) {
    const extension = view.extensions?.EXT_meshopt_compression;
    let data;
    if (extension) {
        if (extension.buffer !== 0) {
            throw new Error('Expected a buffer stored inside the original GLB');
        }
        data = Buffer.alloc(extension.count * extension.byteStride);
        const start = extension.byteOffset ?? 0;
        const end = start + extension.byteLength;
        MeshoptDecoder.decodeGltfBuffer(data, extension.count, extension.byteStride,
            originalData.subarray(start, end), extension.mode, extension.filter);
        delete view.extensions.EXT_meshopt_compression;
        if (!Object.keys(view.extensions).length) {
            delete view.extensions;
        }
    } else {
        if (view.buffer !== 0) {
            throw new Error('Unexpected uncompressed external buffer');
        }
        const start = view.byteOffset ?? 0;
        data = originalData.subarray(start, start + view.byteLength);
    }
    view.buffer = 0;
    view.byteOffset = offset;
    view.byteLength = data.length;
    const padding = Buffer.alloc((4 - data.length % 4) % 4);
    chunks.push(data, padding);
    offset += data.length + padding.length;
}
document.buffers = [{ byteLength: offset }];
for (const field of ['extensionsUsed', 'extensionsRequired']) {
    if (document[field]) {
        document[field] = document[field].filter(name => name !== 'EXT_meshopt_compression');
    }
}
const json = Buffer.from(JSON.stringify(document));
const paddedJson = Buffer.concat([json, Buffer.alloc((4 - json.length % 4) % 4, 0x20)]);
const header = Buffer.alloc(20);
header.write('glTF');
header.writeUInt32LE(2, 4);
header.writeUInt32LE(28 + paddedJson.length + offset, 8);
header.writeUInt32LE(paddedJson.length, 12);
header.write('JSON', 16);
const bin = Buffer.alloc(8);
bin.writeUInt32LE(offset);
bin.write('BIN\0', 4);
writeFileSync(output, Buffer.concat([header, paddedJson, bin, ...chunks]));
