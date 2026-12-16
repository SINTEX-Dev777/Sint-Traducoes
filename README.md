<p align="center">
  <img src="icon.png" alt="Sint Traducoes" width="140" />
</p>

<h1 align="center">Sint Traducoes</h1>

<p align="center">
  Tradutor de tela em tempo real com overlay transparente em <strong>C++ puro</strong> para Windows — leve, rápido e em um único <code>.exe</code> sem dependências externas.
</p>

---

## Recursos

- **100% C++ Nativo (Win32 + GDI+ + WinRT OCR + WinHTTP)**: executável único (`SintTraducoes.exe`), sem Python, Node ou DLLs externas.
- **OCR Nativo do Windows (`Windows.Media.Ocr`)**: leitura direta em memória com modo **HQ 2x (`HALFTONE`)** para textos pequenos e agrupamento inteligente de linhas em parágrafos.
- **Overlay Transparente & Click-Through**:
  - Cliques e rolagem passam direto para o programa/jogo abaixo (`WS_EX_TRANSPARENT`).
  - Invisível para captura de tela (`WDA_EXCLUDEFROMCAPTURE`), nunca lê as próprias traduções.
- **Modos de Seleção**:
  - **Tela Toda**
  - **Área (`Ctrl + Shift + R`)**: arraste um retângulo na tela
  - **Programa `▾`**: escolha uma janela/programa específico para traduzir (acompanha posição e tamanho)
- **Barra Flutuante**: arrastável, com botões de **Minimizar (`—`)** e **Fechar (`✕`)**.
- **Cache LRU em memória**: traduções repetidas aparecem instantaneamente.

## Atalhos Globais

| Atalho | Ação |
| --- | --- |
| `Ctrl + Shift + T` | Traduzir agora |
| `Ctrl + Shift + R` | Selecionar área na tela (ou voltar para Tela Toda) |
| `Ctrl + Shift + X` | Limpar traduções da tela |

## Como Compilar (MinGW-w64)

```bat
build.bat
```
