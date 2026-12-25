'use strict';
const s=new Live(), $=id=>document.getElementById(id);
let overlay='',actor=0,mod=null,used=false,when=0,timer,old='MUTE',savedAt=0;
const held=new Map(),buttons=[],dials=[];
const colors=['#ffaf58','#71dbca','#a2b3ff','#e298d7','#dcda7b'];
const btn=(a,t,c='')=>`<button data-a="${a}" class="${c}">${t}</button>`;
const list=(items,fn)=>items.map(fn).join('');
const pages=['MIX','DRUMS','CYM','TOMS','RIM','BELL','V1','V2','FX','TONAL','MACRO','USER 2','USER 3','USER 4','USER 5','USER 6','V3','V4','PETRI','M1','M2','M3','M4'];
const map={
 JAM:['SC 1','SC 2','SC 3','PAT A','PAT B','FILL','M V1','M V2','1/16','M KICK','M SNR','M HAT'],
 PAT:[...'ABCDEFGH','DRUMS','V1','V2','V3'],
 SCENE:['SC 1','SC 2','SC 3','SC 4','SC 5','SC 6','SC 7','SC 8','FILL','1/8','1/16','1/32'],
 MUTE:'V1 V2 V3 V4 TOMS CYM CLAP RIM BELL KICK SNR HAT'.split(' '),
 DRUMS:'CRASH RIDE BELL TOM1 TOM3 TOM6 CLAP RIM OPEN KICK SNR HAT'.split(' '),
 NOTES:'A A# B F# G G# D# E F C C# D'.split(' '),
 FX:'LOW MID HIGH PUMP DELAY VERB M1 M2 FILL 1/8 1/16 1/32'.split(' '),
 USER:Array(12).fill('·'),MENU:[...layouts.slice(0,6),'FX','SOUND','MIX','GRIDS','MACRO','USER']
};
function toast(t){$('toast').textContent=t;clearTimeout(timer);timer=setTimeout(()=>$('toast').textContent='',850)}
function layer(){return mod==null?s.keys.name:['MUTE','MENU','SCENE'][mod]}
function setKeys(name){old=s.keys.name;s.keys={name,track:s.target};s.pinKeys=true}
function bank(n){
 const v=names[s.target];
 s.stepTarget=null;
 s.knobs=[effects,tones[s.target].split(' ').map(k=>v+' '+k),['Level','Pan','Send'].map(k=>v+' '+k),
 ['X','Y','Chaos'],['M1','M2','M3'],['Master','Pump','Drive']][n].slice(0,3);
 s.pinKnobs=true;
}
function play(){
 s.running=!s.running;
 if(!s.running){if(s.pending)s.restore();for(const t of s.tracks)s.latch(t);if(s.wait!=null)s.start(s.wait)}
}
function open(which){overlay=which;render()}
function act(a){
 const [kind,p]=a.split(':'),i=+p;
 overlay='';
 switch(kind){
 case 'play':play();break;
 case 'snap':if(held.size){toast('RELEASE KEYS');break}if(!s.point||performance.now()-savedAt>=600){s.snap();toast('SNAP OK')}else toast('HOLD 0.6s');break;
 case 'back':s.revert();break;
 case 'pin':s.pin(p);break;
 case 'follow':s.follow=!s.follow;s.pinKeys=s.pinKnobs=false;s.followPage();break;
 case 'more':case 'keys':case 'knobs':case 'layout':case 'scenes':case 'morph':overlay=kind;break;
 case 'layoutpick':setKeys(p);break;
 case 'bank':bank(i);break;
 case 'target':s.keys.track=s.target=i;break;
 case 'mute':s.mute(i);break;
 case 'solo':s.solo=s.solo===i?-1:i;break;
 case 'pick':actor=i;overlay='pat';if(!s.pinKeys)s.keys.track=s.target=i;break;
 case 'pat':s.launch(actor,i);break;
 case 'cancel':s.tracks[actor].next=null;break;
 case 'goto':s.goto(p);break;
 case 'tab':s.goto(s.view,p);break;
 case 'step':s.focus=i;s.followPage();break;
 case 'card':if(s.pinKnobs){toast('PIN KNOBS');break} s.stepTarget=null;s.knobs=[0,1,2].map(j=>s.cards[(i+j)%s.cards.length]);break;
 case 'scene':s.recall(i);break;
 case 'bars':s.morph=i;break;
 case 'pad':press(i);release(i);break;
 case 'fx':toast(p+' / DEMO');overlay='more';break;
 }
 render();
}
$('screen').onpointerdown=()=>savedAt=performance.now();
$('screen').onclick=e=>{const b=e.target.closest('button');if(b)act(b.dataset.a)};
function html(id,v){const el=$(id);if(el.dataset.value!==v){el.innerHTML=v;el.dataset.value=v}}
function pos(){
 s.tracks.forEach((t,i)=>{const a=$('pos'+i);if(a)a.style.width=(100*(t.pos+1)/t.len)+'%'});
 const beat=$('beat');if(beat)beat.textContent=(1+Math.floor(s.beat/16)) + '.' +(1+Math.floor(s.beat%16/4));
}
function editor(){
 const tabs=s.index>=0?list(['SOUND','SEQ','MIX',...(!s.index?['GRIDS']:[])],t=>btn('tab:'+t,t,t===s.tab?'on':'')):btn('goto:PERF',s.view+' / PERF');
 const rows=(s.tab==='SEQ')?list([0,8],start=>'<div class="row">'+list([...Array(8)],(_,i)=>{
  const j=start+i;
  return btn('step:'+j,j+1,s.focus===j?'lit':s.step(s.index,j)[0]?'on':'');
 })+'</div>')+ '<div class="row">'+btn('pick:'+s.index,s.view+' / '+letter(s.tracks[s.index].pat)+' / STEP '+(s.focus+1))+'</div>':
 list([0,2,4],n=>'<div class="row">'+list(s.cards.slice(n,n+2),(k,j)=>btn('card:'+(n+j),k+' '+(s.data[k]??64),s.knobs.includes(k)?'on':''))+'</div>');
 return '<div class="row">'+tabs+'</div>'+rows;
}
function render(){
 html('bar',btn('play',(s.running?'Ⅱ ':'▶ ')+(s.ext?s.externalBpm:s.bpm)+(s.ext?' EXT':' INT'),s.running?'on':'')+
 '<span class="project" title="Демо-проект">P03 <span id="beat"></span></span>'+btn('snap',s.point?'SNAP •':'SNAP',s.point?'on':'')+
 btn('back',s.pending?'WAIT':'RETURN',s.pending?'lit':s.point?'':'dim')+btn('more','MORE'));
 html('bindings',btn('keys','KEYS　'+layer()+' '+names[s.keys.track])+
 btn('pin:keys','PIN','pin '+(s.pinKeys?'lit':''))+btn('knobs','KNOBS　'+(s.pinKnobs?'FIX':s.view))+
 btn('pin:knobs','PIN','pin '+(s.pinKnobs?'lit':'')));
 const perf=s.view==='PERF';
 $('content').style.gridTemplateRows=perf?'repeat(6,1fr)':'repeat(4,1fr)';
 html('content',perf?list(s.tracks,(t,i)=>`<div class="track" style="--t:${colors[i]}">`+
 btn('goto:'+t.name,t.name)+btn('pick:'+i,(t.song?'S ':'')+letter(t.pat)+
 `<span class="line"><i id="pos${i}"></i></span><span class="next">${t.next==null?'':t.next<0?'SONG':'› '+letter(t.next)}</span>`,'pattern')+
 btn('mute:'+i,'M',s.mutes>>i&1?'muted':'')+btn('solo:'+i,'S',s.solo===i?'lit':'')+'</div>')+
 '<div class="scenes">'+list([...Array(8)],(_,i)=>btn('scene:'+i,s.wait===i?'›'+(i+1):i+1,s.wait===i?'lit':s.scene===i?'on':''))+
 btn('morph',s.fade?'MORPH':'M '+s.morph)+'</div>':
 editor());
 html('knobline',list(s.knobs,(k,i)=>`<span>E${i+1}　${k}<b>${s.val(i)}</b></span>`));
 html('dock',list(dock,n=>btn('goto:'+n,n,s.view===n?'lit':'')));
 const title={pat:names[actor]+' / PATTERN',keys:'KEYS / '+layer(),layout:'LAYOUT',knobs:'KNOBS',more:'PERF / TOOLS · DEMO',morph:'MORPH / BARS'};
 let content='';
 if(overlay==='pat')content=list([...'ABCDEFGH'],(l,i)=>btn('pat:'+i,l,s.tracks[actor].next===i?'lit':s.tracks[actor].pat===i?'on':''))+btn('pat:-1','SONG')+btn('cancel','CANCEL');
 if(overlay==='keys')content=list(map[layer()],(t,i)=>btn('pad:'+i,t,held.has(i)?'lit':''))+btn('layout','LAYOUT')+btn('follow',s.follow?'AUTO':'MANUAL')+btn('target:'+((s.keys.track+1)%5),'› '+names[s.keys.track]);
 if(overlay==='layout')content=list(layouts,v=>btn('layoutpick:'+v,v));
 if(overlay==='knobs')content=list(map.MENU.slice(6),(v,i)=>btn('bank:'+i,v));
 if(overlay==='more')content=list(['FILL','GRIDS','STUTTER','REC','PUMP','XY'],v=>btn('fx:'+v,v,'dim'))+btn('morph','MORPH')+btn('layout','LAYOUT')+btn('follow',s.follow?'AUTO':'MANUAL');
 if(overlay==='morph')content=list([...Array(9)],(_,i)=>btn('bars:'+i,i,s.morph===i?'lit':''));
 html('overlay',overlay?'<strong>'+title[overlay]+'</strong>'+btn('close','CLOSE')+content:'');
 buttons.forEach((b,i)=>b.classList.toggle('down',held.has(i)));
 dials.forEach((b,i)=>{b.classList.toggle('down',mod===i);b.firstChild.style.transform='rotate('+(s.val(i)/127*280-140)+'deg)'});
 pos();
}
function press(k){
 if(held.has(k))return;
 const l=layer(),a=map[l][k],h={};held.set(k,h);used=true;
 if(l==='MENU'){if(k<6)setKeys(a);else bank(k-6)}
 else if(l==='PAT'&&k>=8)s.target=s.keys.track=k-8;
 else if(l==='PAT'||a.startsWith('PAT '))s.launch(s.keys.track,l==='PAT'?k:k-3);
 else if(a.startsWith('SC '))s.recall(+a.slice(3)-1);
 else if(l==='MUTE'||a.startsWith('M ')){
   const id=l==='MUTE'?a:a.slice(2);
   h.mute=[1,2,3,4,5,6,7,8,9,10,11,12][map.MUTE.indexOf(id)];
   h.knobs=s.knobs;h.step=s.stepTarget;s.stepTarget=null;s.knobs=['Level','Pan','Send'].map(x=>id+' '+x);
 }else if(l==='FX'||a==='FILL'||a.includes('/')){
   h.key=({'LOW':'Filter','MID':'Filter','HIGH':'Filter','PUMP':'Pump','DELAY':'Delay FB','VERB':'Reverb'})[a]||a;
   h.before=s.data[h.key]??64;s.data[h.key]=({LOW:25,MID:64,HIGH:103})[a]??110;h.applied=s.data[h.key];
 }
 toast(a);render();
}
function release(k,cancel=false){
 const h=held.get(k);if(!h)return;
 held.delete(k);
 if(h.knobs){if(!cancel&&!h.used)s.mute(h.mute);s.knobs=h.knobs;s.stepTarget=h.step}
 if(h.key&&s.data[h.key]===h.applied)s.data[h.key]=h.before;
 render();
}
function down(i){
 if(mod!=null)return;
 mod=i;used=false;when=performance.now();
 setTimeout(()=>{if(mod===i&&!used)open('keys')},180);render();
}
function up(i,cancel=false){
 if(mod!==i)return;
 mod=null;if(overlay==='keys')overlay='';
 if(!cancel&&!used&&performance.now()-when<350){
  if(i===2)play();else if(i===1)setKeys(old);else s.keys.track=s.target=s.target%4+1;
 }
 render();
}
function rotate(i,d){
 used=true;for(const h of held.values())h.used=true;
 if(mod===i){
  if(i===2){if(s.ext)toast('EXT CLOCK');else s.bpm=clip(s.bpm+d,60,200)}
  if(i===1){s.bank=clip((s.bank||0)+d,0,5);bank(s.bank)}
  if(i===0){s.data.Master=clip((s.data.Master??64)+d);toast('MASTER '+s.data.Master)}
 }else s.turn(i,d);
 render();
}
function physical(parent,c,label,i,press,release){
 const b=document.createElement('button');b.className=c;b.innerHTML=label;parent.append(b);
 b.onpointerdown=e=>{b.setPointerCapture(e.pointerId);press(i)};
 b.onpointerup=()=>release(i);b.onpointercancel=()=>release(i,true);
 return b;
}
const codes=['Digit1','Digit2','Digit3',...[...'QWEASDZXC'].map(x=>'Key'+x)];
for(let i=0;i<12;i++)buttons.push(physical($('keys'),'key',codes[i].slice(-1),i,press,release));
for(let i=0;i<3;i++){
 const c=document.createElement('div');c.className='knob';c.style.top=(15+i*26.25)+'%';$('case').append(c);
 const b=physical(c,'','<i></i>',i,down,up);dials.push(b);c.append('E'+(i+1));
 b.onwheel=e=>{e.preventDefault();rotate(i,-Math.sign(e.deltaY))};
 let y;
 b.addEventListener('pointerdown',e=>y=e.clientY);
 b.onpointermove=e=>{if(!b.hasPointerCapture(e.pointerId))return;const d=Math.trunc((y-e.clientY)/4);
 if(d){if(!used&&performance.now()-when<350)up(i,true);y-=d*4;rotate(i,d)}};
}
for(const x of [2,96])for(const y of [3,94])$('case').insertAdjacentHTML('beforeend',`<i class="screw" style="top:${y}%;left:${x}%"></i>`);
document.onkeydown=e=>{
 if(e.ctrlKey||e.altKey||e.metaKey)return;
 if(e.code==='Escape')open('');
 if(mod!=null&&['ArrowUp','ArrowDown'].includes(e.code)){e.preventDefault();rotate(mod,e.code==='ArrowUp'?1:-1)}
 if(e.repeat)return;
 const i=['KeyF','KeyG','KeyH'].indexOf(e.code),k=codes.indexOf(e.code);
 if(k>=0)press(k);if(i>=0)down(i);
};
document.onkeyup=e=>{const i=['KeyF','KeyG','KeyH'].indexOf(e.code);if(i>=0)up(i);release(codes.indexOf(e.code))};
window.onblur=()=>{for(const k of held.keys())release(k,true);if(mod!=null)up(mod,true)};
$('bsp').innerHTML=list(pages,(x,i)=>`<option value="${i}">${i} · ${x}</option>`);
$('bsp').onchange=e=>{s.bsp(+e.target.value);open('')};
$('cc').oninput=e=>{
 const value=+e.target.value;
 if(s.tab==='SEQ'){toast('BSP / SEQ');return}
 toast(s.pickup(value)?s.cards[0]+' '+value:'PICKUP '+value+' / '+(s.data[s.cards[0]]??64));render();
};
$('tempo').oninput=e=>{if(s.ext)s.externalBpm=+e.target.value;else s.bpm=+e.target.value;render()};
$('clock').onclick=()=>{$('clock').classList.toggle('on',s.ext=!s.ext);$('tempo').value=s.ext?s.externalBpm:s.bpm;render()};
$('zoom').onclick=()=>$('case').classList.toggle('zoom');
function loop(){if(s.running){s.tick();render()}setTimeout(loop,15000/(s.ext?s.externalBpm:s.bpm))}
render();loop();
