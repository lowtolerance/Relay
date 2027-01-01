// Minimal single-row test carriers for a generated noise impulse. No song assets.
const noise=Buffer.alloc(768);
let seed=77;
for(let i=0;i<noise.length;++i){
    seed=(Math.imul(seed,1664525)+1013904223)>>>0;
    noise.writeInt8(((seed>>>24)-128)*(1-i/noise.length),i);
}
function xm(){
    const h=Buffer.alloc(336);
    h.write('Extended Module: ');h[37]=26;h.write('Relay test',38);
    h.writeUInt16LE(0x0104,58);h.writeUInt32LE(276,60);
    h[64]=h[68]=h[70]=h[72]=h[74]=1;
    h[76]=6;h[78]=125;
    const pat=Buffer.from([9,0,0,0,0,1,0,5,0,49,1,0,0,0]);
    const instrument=Buffer.alloc(263);
    instrument.writeUInt32LE(263);instrument[27]=1;instrument[29]=40;
    const sample=Buffer.alloc(40);sample.writeUInt32LE(noise.length);
    sample[12]=48;sample[15]=128;
    const data=Buffer.from(noise);
    for(let i=data.length-1;i>0;--i)data[i]-=noise[i-1];
    return Buffer.concat([h,pat,instrument,sample,data]);
}
function s3m(){
    const h=Buffer.alloc(384);
    h[28]=26;h[29]=16;h[32]=2;h[34]=h[36]=1;
    h.writeUInt16LE(0x1320,40);h[42]=2;h.write('SCRM',44);
    h[48]=64;h[49]=6;h[50]=125;h[51]=0xc0;
    h.fill(255,65,96);h[97]=255;
    h[98]=8;h[100]=13;
    h[128]=1;h[142]=24;h.writeUInt32LE(noise.length,144);
    h[156]=48;h.writeUInt32LE(8363,160);h.write('SCRS',204);
    h.writeUInt16LE(71,208);h.set([0xa0,0x40,1,3,0,0],210);
    const data=Buffer.from(noise);for(let i=0;i<data.length;++i)data[i]^=128;
    return Buffer.concat([h,data]);
}
function it(){
    const h=Buffer.alloc(320);
    h.write('IMPM');h[32]=2;h[36]=h[38]=1;
    h.writeUInt16LE(0x0214,40);h.writeUInt16LE(0x0200,42);h[44]=1;
    h[48]=128;h[49]=64;h[50]=6;h[51]=125;h[52]=128;
    h.fill(32,64,128);h.fill(64,128,192);
    h[193]=255;h.writeUInt32LE(208,194);h.writeUInt32LE(288,198);
    h.write('IMPS',208);h[225]=64;h[226]=1;h[227]=48;
    h[254]=1;h[255]=32;h.writeUInt32LE(noise.length,256);
    h.writeUInt32LE(8363,268);h.writeUInt32LE(320,280);
    h[288]=5;h[290]=1;h.set([129,3,60,1,0],296);
    return Buffer.concat([h,noise]);
}
export const pulses={xm:xm(),s3m:s3m(),it:it()};
