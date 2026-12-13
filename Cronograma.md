# Histórico de Desenvolvimento

### Fase 1: Implementação SHA256 (22/09 - 03/10)
- [x] Implementação da função SHA256
- [x] Testes com strings de tamanhos variados
- [x] Medição de tempo de execução
- [x] Organização inicial da estrutura

### Fase 2: Lamport OTS (03/10 - 08/10)
- [x] Implementação completa do Lamport OTS
- [x] Sistema de leitura/escrita de chaves
- [x] Função de assinatura
- [x] Função de verificação

### Fase 3: WOTS (10/10 - 20/10)
- [x] Implementação do WOTS (W=16, L=67)
- [x] Sistema de máscaras
- [x] Comparação com Lamport OTS
- [x] Testes de desempenho

### Fase 4: Reorganização e Testes (21/10 - 29/10)
- [x] Reorganização modular do projeto
- [x] Criação de makefiles individuais
- [x] Biblioteca SHA256 separada
- [x] Script de testes automatizados aprimorado
- [x] Coleta detalhada de métricas de desempenho

### Fase 5: MSS (29/10 - 17/11)
- [x] Assisti a aula do Christof Paar sobre MSS
- [x] Implementando Arvore que gera Hashs
- [x] Corrigindo problemas e gerando assinatura
- [x] implementar verificação da assinatura
- [x] Corrigir Lamport

---

### Fase 6: TESTES (18/11)
- [x] Colocar no padrao do NIST FIPS ( NAO COLOQUEI O MSS)
- [x] Realizar teste de memoria com valgrind

### Fase 7: HORS e artigo
- [x] Procurar mais artigos com assunto relacionados para colocar no artigo.
- [x] Inicar a escrita do artigo com alguns resultados preliminares e trabalhos relacionados
- [x] Implementar algoritmo HORS
- [x] Implementar HORTS
- [x] Testar algoritmos implementados

### Fase 8: Shortpaper SBSEG
- [x] Refazer testes com valgrind
- [x] Focar no artigo
- [x] Trocar lib de hash para openssl

### Fase 9: SPHINCS
- [x] Pesquisar e entender SPHINCS
- [x] Implementar o SPHICS
- [x] Realizar testes
- [x] Atualizar Documentação e testes
- [x] Separar todos os algoritmos em destinatario e remetente

### Fase 10: MQTT
- [x] Testar ESP
- [x] Criar comunicação MQTT pc -ESP
- [x] LOTS
- [x] WOTS
- [] MSS
- [] HORS
- [] HORST
- [] SPHINCS
- [] Testar algoritimos na ESP
---


### TESTE ESP
- [x] LOTS
- [x] WOTS
- [] MSS
- [] HORS
- [] HORST
- [] SPHINCS

## Falar na próxima reunião
Vou pegar o sensor de corrente com a milene
Perguntar sobre capitulo de Resultados no PC(colocar na metodoologia umae etpar preliminar de testes e dapois isso decidi conitnuar os testes no hardware)
WOTS concluido na ESP e testado.



Mudar o template novo 

Posivel banca: Milene e Elverton
---

## Anotações reunião


https://ufsj.edu.br/pic/relatorios.php
- Preencher formulario 1a,4a, 11a, talvez 17
ESSA SEMANA

- olhar se artigo, esta no padrão. (Esta no padrão)   

- analisar ataque de canal lateral  (Tava)

- Relatorio ate dia 23 agora

- Terminar ate novembro

- Pesquisar sobre teste de energia para TCC

agy --conversation=4d085b18-2690-49d4-8d92-4aea1ff51210

Tentar calcular a conta de clock por instrução pra ver se os dados estão batendo

Investigar melhor os tempos 

Realizar tstes com mensagens invalidas

Testar cada parte do algortimo separado

