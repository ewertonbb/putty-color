# PuTTY Color

Versão customizada do **PuTTY para Windows** focada em operação e troubleshooting de redes (switches e roteadores), com **destaque de sintaxe estilo MobaXterm** (em fundo escuro) e **conexão SSH sem telas de interrupção**.

---

## Novos Recursos

### 1. Conexão SSH sem alertas bloqueantes (`putty.exe` e `plink.exe`)
- **Aceite automático de chave SSH (Host Key):** remove a tela/prompt de confirmação (*Accept* / `y/n`) no primeiro acesso a um dispositivo e o alerta *WARNING - POTENTIAL SECURITY BREACH* quando outro equipamento assume o mesmo endereço IP.
- **Armazenamento no Registro do Windows:** as chaves SSH continuam sendo gravadas e atualizadas silenciosamente em `HKEY_CURRENT_USER\Software\SimonTatham\PuTTY\SshHostKeys` (no 1º acesso salva; quando outro equipamento assume o mesmo IP, sobrescreve automaticamente).
- **Supressão de alertas de criptografia legada:** aceita automaticamente algoritmos antigos frequentemente presentes em switches legados sem abrir caixas ou prompts de aviso.
- Aplicado tanto no executável gráfico (`putty.exe`) quanto no utilitário de linha de comando (`plink.exe`).

### 2. Syntax Highlighting estilo MobaXterm (`putty.exe` e `plink.exe`)
Destaque automático em cores RGB vivas (24-bit TrueColour) otimizado para fundo escuro, com prioridade para equipamentos **Huawei (VRP)**, **HPE / Aruba (Comware, ArubaOS-Switch, AOS-CX)** e **Cisco (IOS, IOS-XE, NX-OS)**:

| Categoria | Cor | Exemplos de padrões destacados |
|---|---|---|
| **OK / Ativo** | Verde | `UP`, `connected`, `enabled`, `active`, `forwarding`, `established`, `full`, `a-full`, `1000FDx`, `10GigFD`, `ok`, `yes`, `true`, `permit`, `root`, `master` |
| **Erro / Down** | Vermelho | `DOWN`, `*down` (Huawei), `administratively down`, `err-disabled`, `notconnect`, `disabled`, `inactive`, `fail`, `failed`, `error`, `discarding`, `blocking`, `deny`, `denied`, `shutdown`, `alarm`, `no`, `false` |
| **Aviso / Estado intermediário** | Amarelo | `warn`, `warning`, `half`, `a-half`, `standby`, `backup`, `learning`, `listening`, `init`, `idle`, `timeout`, `mismatch`, `adm`, `altn`, `desi`, `trunk`, `hybrid`, `access`, `tagged`, `untagged` |
| **IPv4 / CIDR** | Ciano | `10.0.0.1`, `192.168.1.0/24` |
| **MAC e IPv6** | Magenta | `aabb-ccdd-eeff` (Huawei/HPE), `aabb.ccdd.eeff` (Cisco), `aa:bb:cc:dd:ee:ff`, `fe80::1/64` *(sem confundir horários como `17:45:00`)* |
| **Interfaces / VLANs** | Azul claro | `GE0/0/1`, `XGE0/0/1`, `10GE1/0/1`, `GigabitEthernet0/0/1`, `Eth-Trunk1`, `Vlanif10`, `Bridge-Aggregation1`, `Vlan-interface10`, `Trk1`, `1/1/24`, `Gi1/0/1`, `Te1/0/1`, `Po1`, `Lo0`, `Vlan10`, `vlan 141`, `voice-vlan 312` |
| **Linhas de erro / aviso / info** | Vermelho / Amarelo / Azul | `Error: ...`, `Warning: ...`, `Info: ...` (Huawei), `% ...`, `Command authorization failed` (Cisco), `ERROR DOWN(motivo)` (Huawei) |

**Comportamento inteligente:**
- **No `putty.exe`:** o destaque é aplicado somente na camada de renderização (`do_paint`), mantendo copiar/colar 100% limpo e preservando cores ANSI já enviadas por servidores Linux (`vim`, `htop`, `ls --color`).
- **No `plink.exe`:** ativa automaticamente o modo ANSI TrueColour (`ENABLE_VIRTUAL_TERMINAL_PROCESSING`) quando a saída é um console interativo (Windows Terminal, PowerShell, CMD) e desativa automaticamente quando a saída é redirecionada para arquivo ou pipe.
- **Customização sem recompilar ([highlight.conf](highlight.conf)):** se houver um arquivo `highlight.conf` na mesma pasta do `putty.exe`/`plink.exe`, ele é carregado automaticamente permitindo alterar cores RGB e adicionar novas palavras-chave, frases, prefixos de linha e interfaces sem precisar recompilar os executáveis. Se o arquivo não existir, todas as regras embutidas funcionam normalmente.

### 3. Opção para ativar/desativar na interface
- O destaque de sintaxe vem **ativado por padrão**.
- Para desativar (ou salvar por sessão), acesse no PuTTY:
  **Window → Syntax highlighting → `[x] Enable network syntax highlighting (MobaXterm style)`**.

---

## Como compilar (Windows com MSVC / Visual Studio Build Tools)

1. Instale o [Build Tools for Visual Studio](https://visualstudio.microsoft.com/downloads/) marcando a carga de trabalho **"Desenvolvimento para desktop com C++"** (inclui **MSVC**, **Windows SDK**, **CMake** e **Ninja**).
2. Abra o **x64 Native Tools Command Prompt for VS** (ou carregue o ambiente com `vcvars64.bat`) na pasta do projeto e execute:
   ```bat
   cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build --target putty plink
   ```

Os executáveis otimizados em modo **Release** serão gerados em `build\putty.exe` e `build\plink.exe`.

---

## Licença

Baseado no código-fonte oficial do [PuTTY](https://www.chiark.greenend.org.uk/~sgtatham/putty/), mantido sob a licença original descrita em [LICENCE](LICENCE).
