// Testes do núcleo no computador:
//   g++ -std=c++17 -I../painel_up ../painel_up/*.cpp testes.cpp -o testes && ./testes "$(mktemp -d)"
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include "nucleo.h"
#define OK(x) do{ if(!(x)){printf("FALHOU linha %d: %s\n",__LINE__,#x);falhou=1;} }while(0)
int falhou=0;
int main(int,char**v){std::string p=v[1];Config cfg;double r=0;
 auto ler=[&](Coletor&c,LeitorOBD&l,double b,int n){for(int i=0;i<n;i++){Leitura x;bool ok=l.ler(x);c.processar(b+r,ok?&x:nullptr);c.registrar_extras(b+r,l.extras(r-1),l.info());r+=1;}};
 double b=1.7e9;
 { Coletor c(p,cfg,b,[]{return (uint64_t)1<<30;});CanalDemo d([&]{return r;});LeitorOBD l(d,[&]{return r;});ler(c,l,b,605);
   OK(c.viagem==1); double km=c.viagens[0].km; c.acertar_hora(5e7); b+=5e7; ler(c,l,b,1); OK(c.viagem==1); OK(c.viagens[0].km-km<.05&&c.viagens[0].km>km); OK(fabs(c.viagens[0].inicio-1.75e9)<1); OK(c.viagens[0].fim-c.viagens[0].inicio<610);
   OK(c.serie(1,b+r-600,300,VEL,LPH).size()>=290); }  // some sem gravar: queda de energia
 { double u=Coletor::ultima_hora(p); OK(u>1.75e9+590); Coletor c(p,cfg,u+60,[]{return (uint64_t)1<<30;}); OK(c.viagens.size()==1); OK(c.serie(1,0,9999,VEL,LPH).size()>=590); OK(!c.sensores_da_viagem(1).empty());
   auto s=c.serie_extra(1,0,600,0x2F); OK(s.size()>=18&&s.size()<=24); }
 { uint64_t livre=0; Coletor c(p,cfg,1.76e9,[&]{return livre;});CanalDemo d([&]{return r;});LeitorOBD l(d,[&]{return r;});ler(c,l,1.76e9,30); OK(c.viagens[0].sem_detalhe); OK(!c.viagens[1].sem_detalhe); OK(access(c.arquivo(1,"amo").c_str(),0)!=0); OK(c.viagens[0].km>1);
   c.processar(1.76e9+r+100,nullptr); OK(c.viagem==0); }
 // quadros: multi-linha, pedaço perdido, outra central, espera (7F..78), lixo
 OK(montar_resposta("7E8100A490201393132\r7E82133343536\r",false).size()==10); OK(montar_resposta("7E8100A490201393132\r7E82233343536\r",false).empty());
 OK(montar_resposta("7E906410012345678\r7E8037F0178\r7E803410D37\r",false)[2]==0x37); OK(montar_resposta("SEARCHING...\rUNABLE TO CONNECT\r",false).empty()); OK(montar_resposta("BUS ERROR\r7E8\r7E80\rZZ\r",false).empty());
 OK(montar_resposta("18DAF11003410D37\r",true)[2]==0x37); OK(codigo_falha(0xC1,0x23)=="U0123"); OK(isnan(decodificar(0x0C,(const uint8_t*)"\1",1)));
 OK(decodificar(0xA6,(const uint8_t*)"\x00\x01\x86\xA0",4)==10000);
 puts(falhou?"COM FALHA":"tudo certo");return falhou;}
