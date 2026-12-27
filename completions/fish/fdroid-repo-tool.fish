# fish completion for fdroid-repo-tool
# Installed as /usr/share/fish/vendor_completions.d/fdroid-repo-tool.fish

complete -c fdroid-repo-tool -f
complete -c fdroid-repo-tool -s c -l config -r -F -d 'Config TOML'
complete -c fdroid-repo-tool -l repo -r -f -d 'Repository name'
complete -c fdroid-repo-tool -l base -r -F -d 'Repository base directory'
complete -c fdroid-repo-tool -l artifacts -r -F -d 'APK directory'
complete -c fdroid-repo-tool -l apk -r -F -d 'Add one APK'
complete -c fdroid-repo-tool -l all -d 'Publish every discovered app'
complete -c fdroid-repo-tool -l yes -d 'Do not ask for confirmation'
complete -c fdroid-repo-tool -l dry-run -d 'Validate and show the plan only'
complete -c fdroid-repo-tool -l json -d 'Machine readable output'
complete -c fdroid-repo-tool -l lang -r -f -a 'zh-CN en-US auto' -d 'Output language'
complete -c fdroid-repo-tool -l listen -r -f -d 'Web listen address'
complete -c fdroid-repo-tool -s V -l version -d 'Show version'
complete -c fdroid-repo-tool -s h -l help -d 'Show help'

complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a ui -d 'Open the TUI'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a web -d 'Start the web UI and API'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a scan -d 'Scan artifacts'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a check -d 'Validate artifacts'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a release -d 'Publish artifacts'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a publish -d 'Publish artifacts'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a verify -d 'Verify published indexes'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a list -d 'List configured repositories'
complete -c fdroid-repo-tool -n '__fish_use_subcommand' -a init -d 'Create a configuration file'

complete -c fdroid-repo-tool -n '__fish_seen_subcommand_from check release publish' -F
