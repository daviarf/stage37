const pack7=(d)=>{const o=[];let a=0,n=0;for(const b of d){a|=b<<n;n+=8;while(n>=7){o.push(a&127);a>>>=7;n-=7}}if(n)o.push(a&127);return o};const unpack7=(s)=>{const o=[];let a=0,n=0;for(const b of s){a|=(b&127)<<n;n+=7;while(n>=8){o.push(a&255);a>>>=8;n-=8}}return o};
/* window.__nome: o modelo que o teclado falso diz ser (padrao SMK-37 Pro); window.__esperado: a chave do modelo cujo pacote deve chegar */
const N=window.__nome||'SMK-37 Pro';
const T=window.__fake={mode:'app',got:null,len:0,log:[],reqs:0};
const ident=(t)=>{const d=new Array(34).fill(0);d[1]=0x59;d[2]=0x11;[...t].forEach((c,i)=>d[6+i]=c.charCodeAt(0));return [0xF0,...pack7(d),0xF7]};
const req=(addr,len)=>{const u=[0,0x59,0x30,0,0,0,0,addr&255,(addr>>>8)&255,(addr>>>16)&255,(addr>>>24)&255,len&255,(len>>8)&255,0];let s=0;for(let i=6;i<14;i++)s+=u[i];u.push(~s&255);return [0xF0,...pack7(u),0xF7]};
const inp={name:N,state:'connected',onmidimessage:null,open:async()=>{}};
const emit=(b)=>setTimeout(()=>inp.onmidimessage&&inp.onmidimessage({data:Uint8Array.from(b)}),1);
let cur=0,queue=[];
const next=()=>{if(!queue.length)return;const [a,l]=queue[0];emit(req(a,l))};
const out={name:N,state:'connected',open:async()=>{},send:(b)=>{b=Array.from(b);
 if(b.length===10&&b[1]===0&&b[2]===0x32){emit(ident(T.mode==='app'?N+'_016':T.mode==='ota'?'ota-'+N+'_016':N+'_490101'));return}
 if(b.length===6&&b[1]===0x22){T.log.push('upgrade em '+T.mode);if(T.mode==='app'){queue=[[0,512],[512,512],[0x400,256],[0xE0000000,0]]}else{queue=[];const L=T.total;T.got=new Uint8Array(L);for(let a=0;a<L;a+=512)queue.push([a,Math.min(512,L-a)]);queue.push([0xF0000000,0])}setTimeout(next,50);return}
 const u=unpack7(b.slice(1,-1));if(u[1]===0x59&&u[2]===0x30){const addr=(u[7]|(u[8]<<8)|(u[9]<<16)|(u[10]<<24))>>>0,len=u[11]|(u[12]<<8),data=u.slice(14,14+len);T.reqs++;const q=queue.shift();if(addr>=0xE0000000){T.log.push('fim '+addr.toString(16)+' '+String.fromCharCode(...data));T.mode=T.mode==='app'?'ota':'novo'}else if(T.got&&T.mode==='ota'){T.got.set(data,addr)}next()}}};
navigator.requestMIDIAccess=async()=>({inputs:new Map([[1,inp]]),outputs:new Map([[1,out]])});
const era=window.Palco.modelo();if(window.__esperado)window.Palco.poeModelo(window.__esperado);const p=await window.Palco.pacote();window.Palco.poeModelo(era);T.total=p.pkg.length-20;T.pkg=p.pkg;document.getElementById('instalar').click();'iniciado '+T.total