// Exercise the real room adapter with a synthetic service. No board or database.
import assert from 'node:assert/strict';
import {EventEmitter} from 'node:events';
import {mkdirSync,writeFileSync} from 'node:fs';
import {resolve} from 'node:path';
import {pathToFileURL} from 'node:url';
const load=(root,p)=>import(pathToFileURL(resolve(root,p)));
const kit=await load(process.env.TAF||'../TAF','src/store/index.js');
const {openChatStore}=await load(process.env.NIGHTLINE||'../Nightline','bbs/src/chat/shared.js');
const hub=new EventEmitter(), records=[];
const members=Array.from({length:200},(_,id)=>({
  user:{id:id+1,handle:'Caller'+String(id+1).padStart(10,'0')},
  hub,t:new EventEmitter(),poke(){},close(){throw Error('connection dropped');},
}));
const log=members.map(({user},i)=>({kind:'msg',created_at:1798850185000+i,handle:user.handle,text:'雪'.repeat(400)}));
const chat={
  channel:()=>({topic:'Chat'}),members:()=>members,typing:()=>members.map(s=>s.user.handle),
  history:()=>log,canShare:()=>true,
};
hub.online=()=>members;
let buffer='';
members[0].t.write=b=>{buffer+=b.toString('ascii');return true;};
members[1].t.write=()=>true;
const collect=()=>{assert.ok(buffer.length);records.push(buffer);buffer='';};
const link=openChatStore(members[0],{chat},kit);
const [view]=[...buffer.matchAll(/\["v","([a-f0-9]{16})"/g)];
assert.ok(view);
collect();
link.receive(JSON.stringify(['V',view[1]]));collect();
const other=openChatStore(members[1],{chat},kit);
other.draft('other caller');assert.equal(buffer,'');
link.draft('private draft');collect();
function say(text){link.line('main',{kind:'msg',created_at:1798850186000,handle:'Friend',text});}
for(let i=0;i<65;++i)say('message '+i);
say('fresh news');collect();
say('dropped');buffer='';
say('after gap');collect();
link.receive('["r",1]');collect();
link.close();other.close();collect();
mkdirSync('build',{recursive:true});
writeFileSync('build/store-chat.txt',records.join('\n')+'\n');
console.log('Synthetic bursts in bytes',records.map(s=>s.length));
