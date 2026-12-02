# Um protocolo de benchmark para os portes BananaOS

O protocolo compara duas builds **do mesmo jogo**, no mesmo aparelho,
firmware, pista/fase e trecho de jogo. O coletor e o relatório abaixo são
os mesmos para todas as builds. O timer, o renderer, o HUD e a política
de telas do jogo não precisam mudar.

Referência: [metodologia v0.5.3.6](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/docs/PERFORMANCE-0.5.0.md),
[launcher run-port](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/system/rootfs/usr/libexec/banana/run-port)
e [banana-perf](https://github.com/JorreFog/BananaLinux/blob/v0.5.3.6/system/rootfs/usr/bin/banana-perf).
O teste oficial de throughput de 30 s a 1992 MHz é um experimento específico
do BananaDS, não a configuração padrão destes testes. Não altere clocks,
perfil, Panfrost ou estado de painéis para usar o coletor.

## Comparação A/B no portátil

1. Abra pelo menu Ports normal. Use a mesma versão do firmware, posição na
   fase, rota/inputs, limite de FPS, filtro, resolução, painéis, brilho e
   alimentação. Comece abaixo de 50 °C quando puder verificar o sensor.
2. Aqueça cinco segundos no trecho de teste. Pelo SSH, use o PID **do
   executável do jogo**, não o do launcher:
   `sh banana-sample.sh PID 60 > A1.external.log`. Jogue o mesmo trecho,
   sem abrir menu, trocar de fase ou suspender. Repita B1, B2, A2, A3, B3,
   voltando à condição térmica inicial entre sessões.
3. No PC, rode
   `python3 banana-external-report.py A1.external.log B1.external.log ...`.
   Confira SHA-256, firmware, duração, governadores, temperatura e
   condições anotadas antes de comparar. O relatório externo resume
   cada sessão; não certifica que elas foram equivalentes.
4. CPU é média do processo, 100% representa um núcleo. RSS é memória
   residente; temperatura e clocks são amostras pontuais. Clock da GPU
   **não é ocupação da GPU**. Campos sem suporte ficam ausentes no resumo,
   não viram zero. Para FPS, use instrumentação interna e separe ticks
   de simulação, chamadas de swap e apresentação física.

## Como aplicar sem reempacotar cada jogo

| Porte | Aplicação |
| --- | --- |
| SM64 | Manter a captura interna do commit 1c41be6. Usar também o coletor externo para versões antigas ou para o mesmo ensaio dos outros portes. |
| MK64 | Launcher preparado para capturar o início ao criar `mk64-arm64-exp/data/benchmark.flag`. Logs `benchmark-startup.*` incluem menus e carregamento; para A/B use a janela externa iniciada em Luigi Raceway. Remova o marcador para uso normal. `profile-video` continua sendo uma opção independente para tempos do HUD e do apresentador. |
| OoT nativo, Shipwright, Zelda3, TMC | Coletor externo no PID do jogo. Não precisa trocar executável, save, controles ou launcher. |
| OoT com ponte | Coletar simultaneamente em arquivos separados no PID principal e no worker gráfico. Não atribuir o consumo do worker ao processo principal nem somar amostras sem alinhar janelas. |

O mesmo launcher pode optar por captura de startup sem se transformar
em supervisor, deixando jogo e sinais no grupo criado pelo BananaOS:

```sh
if [ -f "$state/benchmark.flag" ]; then
    sh "$tools/banana-benchmark-onexec.sh" "$$" "$game" "$state" &
fi
exec "$game" "$@"
```

`$game` deve ser o caminho absoluto do ELF real. O auxiliar espera a
troca por `exec`, confirma que é o mesmo PID, e coleta até 65 segundos.
As sessões incompletas não são aceitas pelo relatório. O protocolo ainda
precisa de amostras físicas pareadas; os testes de integração são no host.
