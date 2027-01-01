import './platform.js';
import './horizon.js';
import './motion.js';
import {settings,palette} from './settings.jsx';
import {art} from './art.jsx';
import {replies} from './replies.jsx';
import {Screen,hex} from 'taf/term/screen.js';
import {createElement as h,Fragment} from 'taf/ui/node.js';
import {layout} from 'taf/ui/layout.js';
import {paint} from 'taf/ui/draw.js';
import {matchesSize} from 'taf/ui/responsive.js';
import {truncate,strWidth} from 'taf/term/width.js';

const safe=s=>String(s??'').replace(/[\x00-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069]/g,' ');
const fit=(s,n)=>{s=safe(s);return n<1?'':strWidth(s)>n?truncate(s,n):s};
const pad=(s,n)=>{s=fit(s,n);return s+' '.repeat(Math.max(0,n-strWidth(s)))};
const align=(s,n)=>{s=fit(s,n);return pad(' '.repeat(Math.max(0,(n-strWidth(s))>>1))+s,n)};
function tail(query,n){
  let t=Array.from(safe(query));
  while(t.length && strWidth(t.join(''))>n)t.shift();
  return t.join('')+'▌';
}
function words(s,n){
  const a=[];let line='';
  for(let part of safe(s).split(/\s+/)){
    if(strWidth(line+' '+part)>n&&line){a.push(line);line=''}
    line+=(line?' ':'')+part;
  }
  if(line)a.push(line);return a;
}
globalThis.render = m=>{
  const {w,H,page,top=0,items=[],current=0}=m;
  const {base,card,bar,hot,text,sub,gold,violet,dim}=palette(m);
  const screen=new Screen(w,H);
  screen.clear({fg:text,bg:base});
  const wide=matchesSize({cols:w,rows:H},{minCols:83,minRows:19}),small=w<67;
  const spans=[];
  function put(x,y,width,tree,height=1){
    if(width<=0||y<0||y>=H||height<1)return;
    const frame=layout(screen,tree,{x,y,w:width,h:height});
    paint(screen,frame);
    for(const n of frame.nodes){
      let id=Number(n.props.id),a=n.area;
      if(id&&a.right>a.left&&a.bottom>a.top)spans.push(id,a.left,a.top,a.right,a.bottom);
    }
  }
  function line(x,y,n,s,fg=text,bg=base,id=0){
    if(n>0)put(x,y,n,<text fg={fg} bg={bg} w={n} id={String(id)}>{pad(s,n)}</text>)
  }
  function Button({id,label,n,active=false,color=hot}){
    return <text w={n} id={String(id)} fg={active?base:color} bg={active?color:bar}>{align(label,n)}</text>
  }
  const action=(x,y,n,id,label,on=false,c=hot)=>put(x,y,n,<Button label={label} n={n} id={id} active={on} color={c}/>);
  const inset=small?1:2, W=w-inset*2;
  if(H<10||w<34){
    line(0,1,w,' TAF RELAY',hot);line(0,3,w,' Enlarge this pane',text);
    line(0,5,w,' Ctrl+Shift+Z   Expand',sub,card,39);
  }else{
    // Native hit testing consumes the very same clipped areas as the TAF painter.
    let nav=top;
    if(!top){
      line(0,0,w,'  ▸ TAF RELAY    /    '+['BOARDS',m.post===1?'NEW REPLY':m.post===2?'OUTBOX':'OFFLINE MAIL','SCRIPTS','ANSI ART','SETTINGS'][page],hot,base,1);
      if(w>=62)line(w-22,0,22,m.overlay?'ESC   Back to call':'NATIVE    0.11.0',sub);
      nav=1;
    }
    const labels=m.overlay?['Esc  Return to session']:w<45?['BBS','Mail','Run','Art','Play','Log','Set']:w<84?['Boards','Mail','Script','Art','Replay','Files','Setup']:['F2  Boards','F3  Mail','F4  Scripts','F5  Art','F6  Replay','F7  Files','F8  Settings'];
    const active=page<4?page:6;
    let sizes=labels.map((_,i)=>Math.floor((i+1)*w/labels.length)-Math.floor(i*w/labels.length));
    put(0,nav,w,<row>{labels.map((label,i)=><Button n={sizes[i]} label={label} id={i+1} active={active===i} color={active===i?hot:sub}/>)}</row>);
    const y=nav+2,last=H-2;
    function footer(msg){line(0,H-1,w,'  '+msg,sub,card)}
    const panel={m,w,H,inset,W,y,last,screen,put,line,action,footer,base,card,bar,hot,text,sub,gold,violet,dim,pad,align,fit};
    if(page===3)art(panel);
    else if(page===4)settings(panel);
    else if(page===1 && m.post)replies(panel);
    else if(page===0){
      const names=small?['All','Saved','Stars','List']:['All','Saved','Favorites','Discover'];
      let sz=small?[5,7,7,6]:[7,9,13,12], tabs=sz.reduce((a,b)=>a+b);
      if(!small||w>=48){
        put(inset,y,tabs,<row>{names.map((s,i)=><Button id={10+i} n={sz[i]} active={m.filter===i} color={m.filter===i?violet:sub} label={s}/>)}</row>)
      }else{
        tabs=10;action(inset,y,tabs,14,names[m.filter]+' ›',true,violet)
      }
      line(inset+tabs+1,y,W-tabs-1,' / '+(m.searching?tail(m.query,W-tabs-5):m.query||'Search boards'),m.searching?hot:sub,card,15)
      let left=wide?Math.floor(W*.57):W, body=y+2, rows=last-body-1;
      const label=small?'BOARDS':'BOARD NAME';
      let proto=small?9:12,group=left>=56?16:0,name=left-proto-group;
      line(inset,body,left,pad('  '+label+(m.sort===1?' ↑':'')+'  ·  '+m.total,name)+pad(group?(m.sort===2?'GROUP ↑':'GROUP'):'',group)+(m.sort===3?'PROTOCOL ↑':'PROTOCOL'),dim,base,16);
      let count=Math.min(rows,items.length);
      if(count>0)put(inset,body+1,left,
        <column>{items.slice(0,count).map(([title,bucket,transport,fav],i)=>{
          let on=i===current,bg=on?hot:i%2?base:card,fg=on?base:text;
          return <row id={String(100+i)} h={1} w={left}>
            <text w={name} fg={fav&&!on?gold:fg} bg={bg}>{pad((on?'▸ ':fav?'★ ':'  ')+title,name)}</text>
            {group>0?<text w={group} fg={on?base:sub} bg={bg}>{pad(bucket,group)}</text>:null}
            <text w={proto} fg={on?base:violet} bg={bg}>{pad(transport,proto)}</text>
          </row>
        })}</column>,count);
      if(!m.total)line(inset,body+2,left,'  No matches. Try All or clear the search.',sub,card,10);
      if(wide){
        let x=inset+left+2,n=W-left-2;
        screen.fill(x,body,n,last-body,' ',{fg:text,bg:card});
        if(m.total){
          const detail=(dy,s,c=text,id=0)=>line(x+2,body+dy,n-4,s,c,card,id);
          detail(0,m.star?'★  FAVORITE':m.saved?'SAVED BOARD':'PUBLIC LIST',gold,18);
          detail(2,m.title,text);detail(3,m.address,hot);
          let info=words(m.about,n-4).slice(0,Math.max(0,Math.min(4,last-body-9)));
          info.forEach((s,i)=>detail(5+i,s,sub));
          if(last-body>=13)detail(last-body-4,m.stats,dim);
          if(last-body>=11)detail(last-body-3,m.profile,violet);
          if(last-body>=7){
            let half=Math.floor((n-5)/2);
            action(x+2,last-2,half,17,'Connect',true);
            action(x+3+half,last-2,n-5-half,18,m.star?'Unstar':'Favorite',false,gold);
          }
        }
      }
      if(m.total&&last>body)line(inset,last,left,small?m.address:'  '+(m.index+1)+' / '+m.total+'    '+m.address,dim,base,17);
      footer(m.searching?'Type to filter    Enter  Done    Esc  Clear':w<45?'Enter Dial   / Find   S Star':w<88?'Enter Dial   / Find   S Star   Tab Filter   D Directory':'Enter  Connect    /  Search    S  Favorite    Tab  Filter    R  Sort    D  Directory')
    }else if(page===1&&!m.reading){
      const extra=small?12:18, box=m.loaded?(small?8:17):0;
      line(inset,y,W-extra-1-box,' / '+(m.searching?tail(m.query,W-extra-5-box):m.query||'Find a message'),m.searching?hot:sub,card,15);
      if(box)action(w-inset-extra-box,y,box-1,43,(small?'B ':'B  Outbox  ')+(m.queued||0),false,m.queued?gold:hot);
      action(w-inset-extra,y,extra,20,'O  Open QWK',true);
      if(!m.loaded){
        const center=(k,v,c)=>line(inset,k,W,align(v,W),c);
        let at=y+Math.max(2,Math.floor((last-y-6)/2));
        center(at,'╲──────╱',violet);center(at+1,' ╲____╱ ',hot);
        center(at+3,'Read a QWK packet offline',text);center(at+5,'Open a local .QWK or .ZIP file',sub);
        if(at+7<=last)action(Math.floor(w/2)-10,at+7,20,20,'Choose packet',true)
      }else{
        line(inset,y+2,W,'  '+m.title+'   /   '+m.area+'   ('+m.total+')',violet,card,21)
        const sender=Math.floor(W*.28),date=small?0:14,subject=W-sender-date;
        line(inset,y+3,W,pad('  SUBJECT',subject)+pad('FROM',sender)+(date?'DATE':''),dim);
        const count=Math.min(items.length,last-y-3);
        if(count>0)put(inset,y+4,W,<column>{items.slice(0,count).map(([title,name,when],i)=>
          <text id={String(100+i)} w={W} h={1} fg={current===i?base:text} bg={current===i?hot:i%2?base:card}>
          {pad((current===i?'▸ ':'  ')+title,subject)+pad(name,sender)+pad(when,date)}</text>)}</column>,count)
        if(!m.total)line(inset,y+5,W,'  No messages in this view.',sub);
        if(m.excerpt && last-(y+4+count)>=6){
          const head=last-5, max=W-4;
          line(inset,head,W,'  '+m.route,hot,bar,28);
          screen.fill(inset,head+1,W,5,' ',{fg:text,bg:card});
          const excerpt=words(m.excerpt,max);
          excerpt.slice(0,3).forEach((t,i)=>line(inset+2,head+1+i,max,t,text,card));
          line(inset+2,last,max,'Enter  Read message',sub,card,28);
        }
      }
      footer(m.searching?'Enter  Done    Esc  Clear':'Enter  Read    Tab  Area    /  Find    B  Outbox    O  Open    Del  Close packet')
    }else{
      const mail=page===1;
      if(mail){
        line(inset,y,W,' '+m.title,gold,bar);
        line(inset,y+1,W,' '+m.from+'  →  '+m.to,text,card);
        line(inset,y+2,W,' '+m.area+'   '+m.date,sub,card);
        const links= W<51?['Back','P','T','Reply','Box']:['‹ Inbox','Parent','Thread','R  Reply','B  Outbox'];
        const spans=W<51?[6,3,3,8,6]:[10,8,9,10,10];
        let x=inset;
        links.forEach((label,i)=>{action(x,last,spans[i],[22,23,24,40,43][i],label,i===3);x+=spans[i]+1});
        footer(small?'R  Reply   B  Outbox   Esc  Inbox':'↑ ↓  Scroll   ← →  Message   P  Parent   T  Thread   Esc  Inbox');
      }else{
        line(inset,y,W,m.loaded?m.title:'Post-login scripts',gold);
        line(inset,y+1,W,m.address||'Preview a local script before connecting.',sub);
        action(inset,y+2,13,25,'O  Open…',!m.loaded);
        if(m.loaded){action(inset+14,y+2,9,26,'Clear');if(m.live&&w>=43)action(inset+24,y+2,15,27,'F9  Run…',true)}
        line(inset,last,W,m.stats,violet);
        footer(m.overlay?'F9  Review and run    Esc  Return to session':'F2  Boards    Ctrl+Shift+F8  Review during a call');
      }
      const first=y+4;
      screen.fill(inset,first,W,last-first,' ',{fg:text,bg:card});
      if(m.lines.length)put(inset,first,W,<column>{m.lines.map((s,i)=>
        <text h={1} w={W} bg={card} fg={mail?text:s.trim().startsWith('#')?dim:hot}>{pad(' '+s,W)}</text>)}</column>,Math.max(0,last-first));
    }
  }
  // Direct color cell handoff. No terminal escape parser touches UI text.
  const payload=new Uint32Array(4+w*H*4+spans.length);
  payload.set([w,H,spans.length,top]);
  for(let i=0;i<w*H;i++){
    let g=screen.ch[i], j=4+i*4;
    payload[j]=g?.codePointAt(0)||32;
    payload[j+1]=screen.fg[i]&0xffffff;
    payload[j+2]=screen.bg[i]&0xffffff;
    payload[j+3]=g===''?32:screen.ch[i+1]===''?16:0;
  }
  payload.set(spans,4+w*H*4);
  return payload.buffer;
}
