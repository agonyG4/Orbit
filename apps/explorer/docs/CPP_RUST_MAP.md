# Explorer: mapa da fronteira C++ / Rust

Levantamento de 11 de novembro de 2026, referente ao Explorer em `apps/explorer`.
O objetivo é manter em C++ a integração necessária com Qt e transferir a lógica
independente para Rust. A classificação é uma avaliação do código atual, não
uma prova de que nenhuma regra adicional possa ser extraída. Arquivos `.h` em
`core/include` descrevem principalmente a ABI Rust/C++; headers de `src`
declaram os objetos e contratos Qt. Os testes C++ exercitam essa integração e
não foram classificados como código de produção a portar.

## Candidatos a investigação

1. **Inicialização de traduções:** Rust decodifica nomes ASCII, filtra extensões
   ASCII, extrai nomes-base e ordena nomes ASCII sem empates;
   `src/explorer_application.cpp` ainda fornece callbacks para decodificação e
   ordenação Qt nos demais casos e filtragem de
   sufixos não ASCII. Avaliar a migração desses
   callbacks com paridade de codificação, ordenação e casos Unicode. O arquivo
   possui alterações locais preexistentes que devem ser preservadas.
2. **Transporte dos processos:** `backend/one_shot_cli_transport.cpp` e
   `backend/persistent_worker_transport.cpp` coordenam processos, sinais,
   timeouts e cancelamentos. Fila, protocolo, captura e decisões de ciclo de
   vida já usam Rust. Rever se alguma política restante pode ser extraída sem
   perder a ordem dos eventos e a proteção contra reentrância; `QProcess` e
   `QTimer` continuam na fronteira Qt. Testes: `tst_backend_client` e
   `tst_persistent_worker_transport`.
3. **Navegação e projeção de resultados:** `controllers/navigation_controller.cpp`
   coordena o cache de linhas, modelo, watcher e backend; estado e política do
   cache já estão em Rust. Investigar a propriedade das linhas antes de alterar
   a interface, preservando notificações e gerações. `tst_navigation_controller`
   cobre os principais fluxos. Uma revisão adicional confirmou que o planejamento
   de listagem, o controle das requisições e a seleção de metadados já passam
   pelo core. O fluxo restante aplica operações ao modelo Qt e protege cada
   ponto de emissão contra destruição ou navegação reentrante.
4. **Compatibilidade de configurações e associações:** `settings_service.cpp` e
   `mime_apps_service.cpp` mantêm adaptações e fallbacks Qt, inclusive semântica
   de INI e locking. Investigar substituição apenas com testes de equivalência
   e atomicidade; parsing e decisões principais já estão no core. No fallback
   de configurações, o Rust já decide as chaves e projeta os valores; QSettings
   mantém as conversões QVariant, sincronização e merge com alterações externas.
   QLockFile mantém a interoperabilidade entre processos, coberta pelo teste
   `serializesWithQSettingsLockAndMergesRecentExternalChanges`.

## Inventário dos arquivos `.cpp` de produção

A lista abaixo agrupa arquivos quando sua responsabilidade na fronteira é
semelhante. O fato de um arquivo ter sido classificado como ponte não implica
que todo branch nele seja inevitavelmente Qt.

### Inicialização

- `src/main.cpp`: ponto de entrada e chamada da aplicação Qt.
- `src/explorer_application.cpp`: composição de serviços e controllers,
  engine QML, janelas, instrumentação e callbacks de tradução descritos acima.

### Controllers

- `archive_controller.cpp`, `device_controller.cpp`,
  `file_operations_controller.cpp`: projetam os efeitos dos estados Rust em
  chamadas aos serviços e sinais Qt.
- `explorer_settings_controller.cpp`: sincroniza propriedades, persistência e
  sinais; comparação e decisões principais usam Rust.
- `navigation_controller.cpp`: coordena modelo, cache de linhas, watcher,
  timers e serviços; políticas de navegação e cache usam Rust.
- `open_with_controller.cpp`: integra descoberta MIME, catálogo e lançamento;
  seleção e validação usam Rust.
- `portal_controller.cpp`: integra seleção e callbacks Qt; decisões do diálogo
  usam Rust, com consulta Qt para recursos quando necessária.
- `preview_controller.cpp`: conecta fila e política Rust ao modelo e timers Qt.
- `recent_controller.cpp`: projeta registros e datas Qt e coordena carregamento;
  merge e armazenamento usam Rust.
- `selection_controller.cpp`, `sidebar_favorites_controller.cpp`: sincronizam
  modelos, sinais e valores Qt com estados e políticas Rust.
- `thumbnail_preparation_controller.cpp`: coordena timers, tarefas e serviços;
  política de preparação e varredura usam Rust, com callbacks Qt para casos
  específicos de plataforma.
- `app_state_facade.cpp`: fachada QML, composição de sinais e adaptação entre
  os controllers e Qt; políticas extraídas e operações de caminhos usam Rust.

### Serviços

- `archive_operation_service.cpp`, `directory_metrics_service.cpp`,
  `file_operation_service.cpp`, `filesystem_service.cpp`: adaptam requisições,
  resultados e sinais Qt; rastreamento e políticas relevantes usam Rust.
- `clipboard_service.cpp`, `file_uri_list.cpp`: integram clipboard, imagens,
  MIME e URLs Qt; seleção e preparação de listas usam Rust.
- `desktop_application_catalog.cpp`, `desktop_file_id.cpp`, `xdg_paths.cpp`:
  adaptam catálogo, ambiente e valores Qt; descoberta, IDs e regras XDG usam o core.
- `directory_watch_service.cpp`: conecta `QFileSystemWatcher` e debounce ao
  estado Rust.
- `freedesktop_icon_theme_catalog.cpp`, `icon_theme_service.cpp`: aliases da
  implementação AstreaSDK.
- `launch_service.cpp`, `wallpaper_service.cpp`, `windows_launch_controller.cpp`:
  executam processos e publicam sinais Qt; políticas e estados extraídos usam Rust.
- `mime_apps_service.cpp`, `settings_service.cpp`: integração de dados e
  fallbacks Qt descritos nos candidatos acima.
- `recent_store.cpp`: datas, URLs, projeção e execução assíncrona Qt; merge,
  persistência, estado e metadados de caminhos normais usam Rust.
- `thumbnail_preparation_policy.cpp`: converte datas e strings Qt para a
  política Rust.

### Backend, modelos e runtime

- `backend/fake_backend_client.cpp`: infraestrutura de teste do cliente Qt.
- `backend/rust_backend_client.cpp`: projeção do protocolo Rust em valores e
  sinais Qt.
- `backend/one_shot_cli_transport.cpp`, `backend/persistent_worker_transport.cpp`:
  integração de processos e protocolo, com oportunidade de revisão acima.
- `models/directory_model.cpp`, `models/sidebar_favorites_model.cpp`: modelos,
  roles e notificações Qt; planejamento e índices usam Rust.
- `runtime/astrea_icon_image_provider.cpp`: integração AstreaSDK.
- `runtime/explorer_runtime_paths.cpp`, `runtime/startup_trace.cpp`: wrappers Qt
  de resolução e instrumentação implementadas no core.
- `runtime/thumbnail_image_provider.cpp`: leitura e cache de `QImage`;
  planejamento e política de cache usam Rust.

## Limites da avaliação

### Revisão complementar de 13 de novembro de 2026

- **Operações de arquivo:** o QML lê o estado do controller diretamente;
  a fachada deixou de repetir 12 propriedades de progresso. O contrato de
  apresentação continua em `AppState.qml`.
- **MIME:** a consulta, a validação e a atualização das associações usam o
  core; `QLockFile` mantém a coordenação Qt para a escrita. O teste
  `mime_apps_service` cobre a recusa enquanto outro escritor mantém o lock.
- **Navegação:** a revisão do fluxo de resultados encontrou projeção no modelo
  Qt e verificações de geração após sinais que podem causar reentrada; o teste
  `navigation_controller` passou. Essa revisão não cobre todo o controller.
- **Transportes e traduções:** os trechos Qt remanescentes observados cuidam
  respectivamente de processos/sinais e de compatibilidade com a comparação,
  ordenação e decodificação Qt. Não foi demonstrado benefício em substituí-los.

### Revisão complementar de 12 de novembro de 2026

- **Transportes:** a captura aplica em `QByteArray` a decisão de limite do
  core; filas, protocolo e decisões de ciclo de vida também passam pelo Rust.
  Os buffers e objetos restantes servem à leitura de `QProcess` e aos sinais
  Qt. Uma mudança de propriedade dos bytes requer avaliar cópias e duração dos
  dados, além de preservar a ordem dos eventos.
- **Traduções:** a decodificação e ordenação fora do subconjunto ASCII ainda
  recorrem a Qt para preservar nomes inválidos, Unicode e empates. Os testes
  de `runtime_paths` cobrem esses casos; não há equivalência demonstrada para
  eliminar os callbacks restantes.
- **Navegação:** a elegibilidade da cobertura e a verificação de diretório já
  usam funções Rust. A construção da chave e a consulta ao cache devem
  continuar adiadas quando o caminho está vazio ou já é o atual.

Os 44 arquivos `.cpp` foram distribuídos entre revisões independentes e
conferidos contra o estado do checkout. O grafo de código tinha trechos parciais
ou metadados alterados; as revisões recorreram à leitura direta. Dependências Qt,
paridade de comportamento e reentrância precisam ser verificadas em cada
migração. Este inventário não mede percentual de lógica restante, nem garante
que um arquivo classificado como ponte não contenha uma regra a extrair.
