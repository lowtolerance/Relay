// From a Relay checkout, point RELAY_SCENE_ROOT at TAF-Retro.
// Keep this entirely local. No game or captured network data is needed.
import {mkdirSync,writeFileSync} from 'node:fs';
import {frame,setup} from '../rbi/transport.mjs';
mkdirSync('build',{recursive:true});
for (const [i,name] of ['mesh-scene','mesh-scene2','scene3'].entries()) {
  const {packets}=await import('./'+name+'.mjs');
  if(packets.length!==120) throw Error('Fixture count changed');
  const version=i+1;
  const raw=packets.flatMap(packet=>{
    const size=Buffer.alloc(4);
    size.writeUInt32LE(packet.length);
    return [size,packet];
  });
  writeFileSync('build/scene'+version+'.raw',Buffer.concat(raw));
  const lines=[setup({scene:version,size:i?[640,480]:[320,240]},[],version),
    ...packets.map((packet,n)=>frame(packet,version,n+1,{kind:'snapshot',bytes:Buffer.of(n+1)}))];
  writeFileSync('build/scene'+version+'.wire',lines.join('\n')+'\n');
}

// These draws have depth-rejected pixels before the first visible texture
// sample, including groups that start partway across the scanline.
const sample=await import('./scene3.mjs?occluded');
const raw=sample.packets.flatMap(p=>{
  const length=Buffer.alloc(4);
  length.writeUInt32LE(p.length);
  return [length,p];
});
writeFileSync('build/occluded.raw',Buffer.concat(raw));
