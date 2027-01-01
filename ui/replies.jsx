export function replies({m,screen,y,last,inset:x,W,line,action,footer,base,card,bar,hot,text,sub,gold,violet,dim,pad,fit}) {
  const small=W<56;
  if(m.post===1){
    line(x,y,W,' '+(m.private?'PRIVATE':'REPLY')+'   '+m.sender+'  →  '+m.recipient,gold,base);
    const prefix=small?' Subj  ':' Subject  ';
    line(x,y+1,W,prefix+m.subject,m.isSubject?hot:text,bar,45);
    const body=y+3;
    if(body<last){
      screen.fill(x,body,W,last-body,' ',{fg:text,bg:card});
      for(const [i,s] of m.lines.entries()) if(body+i<last)
        line(x,body+i,W,' '+s,text,card,46);
    }
    const value=m.isSubject?m.subject:(m.lines[m.cy]||'');
    const cx=x+(m.isSubject?prefix.length:1)+m.cx;
    const cy=m.isSubject?y+1:body+m.cy;
    if(cx<x+W&&cy<last)line(cx,cy,1,value[m.cx]||' ',base,hot);
    action(x,last,small?12:18,41,small?'F9 Queue':'F9  Queue reply',true);
    action(x+(small?13:19),last,small?12:16,42,'Esc  Cancel');
    if(!small)line(x+36,last,W-36,m.used+' / 8192',dim);
    footer(small?'Tab  Switch   F9  Queue':'Tab  Switch field    Ctrl+S  Queue    Esc  Cancel    Local draft');
    return;
  }
  line(x,y,W,' OUTBOX   /   '+m.queued+' queued',violet,base);
  if(m.queued){
    let subject=Math.floor(W*.52), who=W-subject-(small?0:10);
    line(x,y+1,W,pad('  SUBJECT',subject)+pad('TO',who)+(small?'':'AREA'),dim);
    m.mailItems.forEach(([title,to,area,priv],i)=>{
      const on=i===m.picked;
      line(x,y+2+i,W,pad((on?'▸ ':'  ')+(priv?'* ':'')+title,subject)+pad(to,who)+(small?'':area),
        on?base:text,on?hot:i%2?base:card,600+i);
    });
    action(x,last,small?10:17,44,small?'E Export':'E  Export .REP',true);
    action(x+(small?11:18),last,small?8:13,47,'Edit');
    action(x+(small?20:32),last,small?9:13,48,'Delete',false,gold);
  }else{
    line(x,y+2,W,' Open a message and press R to reply.',sub,card);
    action(x,last,16,42,'‹  Back',true);
  }
  if(m.status)line(x,last-1,W,' '+m.status,sub);
  footer(small?'Enter Edit  E Export  Esc Back':'Enter  Edit    E  Export    Del  Remove    Esc  Back to mail');
}
