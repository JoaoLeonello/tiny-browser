# tiny-browser

Navegador web escrito do zero em C++17. Ele baixa a página por HTTP ou HTTPS, monta a árvore do HTML, aplica o CSS, calcula o layout e desenha o resultado numa janela SDL2. Não usa nenhum motor de navegador pronto: rede, parser, cascata e layout estão todos neste repositório, em cerca de 2 mil linhas.

![Página de demonstração](docs/demo.png)

Projeto irmão do [tiny-compiler](https://github.com/JoaoLeonello/tiny-compiler). As fases são parecidas (texto vira tokens, tokens viram árvore, a árvore vira algo que a máquina mostra), só que aqui a saída é uma página na tela em vez de assembly.

## Fases

| Fase | Arquivo | O que faz |
|------|---------|-----------|
| Rede | `src/net.cpp` | Parser e resolução de URLs relativas (`../`, `//host`, `?query`), HTTP/1.1 sobre sockets TCP, HTTPS com OpenSSL (SNI e verificação de certificado e de hostname), redirecionamentos, corpo em `chunked`, conversão de Latin-1 para UTF-8 e `file://` |
| HTML | `src/html.cpp` | Tokenizador e construtor da árvore (DOM). Trata comentários, atributos com e sem aspas, tags vazias (`<br>`, `<img>`), entidades nomeadas e numéricas, texto cru de `<script>` e `<style>`, e fechamento implícito de `<p>`, `<li>`, `<td>`, `<tr>` |
| CSS | `src/css.cpp` | Parser de folhas de estilo, seletores de tag, classe, id, descendente e filho (`>`), especificidade, ordem da cascata, `style=""` inline, herança, atalhos (`margin`, `padding`, `border`, `background`), unidades `px`, `em`, `rem` e `pt` (e `%` em `font-size`), cores nomeadas, `#hex` e `rgb()`, e `@media` avaliado pela largura da janela. Atributos antigos como `align`, `bgcolor` e `width` também viram estilo |
| Layout | `src/layout.cpp` | Fluxo de blocos com margem, borda e padding, colapso de margens entre irmãos, centralização com `margin: auto`, quebra de linha com a medida real de cada palavra, `text-align`, `white-space: pre`, listas numeradas e com marcador, e tabelas com largura de coluna calculada pelo conteúdo (com `colspan`) |
| Pintura e interface | `src/main.cpp` | Desenha a lista de comandos de pintura com SDL2 e SDL2_ttf, guarda cada texto já renderizado como textura e só desenha o que está visível. Cuida da barra de endereço, da rolagem, do clique em links, do histórico de voltar e do título da janela |

O que fica de fora: JavaScript, imagens, formulários, flexbox e grid, `float`, `position`, pseudo-classes (`:hover`, `:first-child`), seletores de atributo, cookies, cache e compressão gzip.

## Compilando

Precisa de `g++`, `make`, SDL2, SDL2_ttf, OpenSSL e da fonte DejaVu. No Ubuntu:

```sh
sudo apt install build-essential libsdl2-dev libsdl2-ttf-dev libssl-dev fonts-dejavu-core
make
make test
```

No WSL2 a janela abre pelo WSLg.

## Uso

```sh
./tiny-browser                                  # página inicial com instruções
./tiny-browser https://news.ycombinator.com/
./tiny-browser info.cern.ch                     # sem esquema, tenta https://
./tiny-browser examples/demo.html               # arquivo local
./tiny-browser --screenshot page.bmp example.com   # renderiza uma vez, salva em BMP e sai
```

| Ação | Tecla |
|------|-------|
| Editar endereço | clique na barra ou `Ctrl+L`, depois `Enter` |
| Rolar | roda do mouse, setas, `Page Up`/`Page Down`, `Espaço`, `Home`, `End` |
| Voltar | botão `←`, `Backspace` ou `Alt+←` |
| Recarregar | `F5` ou `Ctrl+R` |

Com `SDL_VIDEODRIVER=offscreen`, o `--screenshot` roda sem abrir janela. As imagens deste README foram geradas assim.

## Exemplo com uma página real

A primeira página da web, ainda no ar no servidor da CERN:

![info.cern.ch](docs/cern.png)

## Testes

`tests/test.cpp` cobre as partes que não dependem da janela: resolução de URLs, decodificação `chunked` e de charset, entidades, construção do DOM com tags fechadas implicitamente, especificidade, herança, atalhos de CSS, combinador de filho, `@media` e atributos de apresentação. Roda com `make test`.

## Limitações conhecidas

- Uma página com muito CSS fica mais lenta, porque cada elemento é comparado com todas as regras. Indexar as regras pelo seletor mais à direita (tag, classe ou id) resolveria.
- O `@media` usa uma largura fixa de 1024px e não é reavaliado quando a janela muda de tamanho.
- Sites montados com flexbox ou grid (a Wikipédia, por exemplo) aparecem como uma coluna só.
- Cada download bloqueia a interface até terminar.
- Usa só a família DejaVu. Do `font-family`, o navegador só aproveita se a fonte é monoespaçada ou não.
