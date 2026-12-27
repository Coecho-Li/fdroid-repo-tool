# fish completion for fdroid-repo-client
# Installed as /usr/share/fish/vendor_completions.d/fdroid-repo-client.fish

complete -c fdroid-repo-client -f

function __fdroid_repo_client_positionals
    set -l tokens (commandline -opc)
    set -e tokens[1]
    set -l skip 0
    for tok in $tokens
        if test $skip -eq 1
            set skip 0
            continue
        end
        switch $tok
            case --server -s --config -c --lang --app --appids --version-code --upload --preview --typed --name --summary --description --license --categories --source-code --issue-tracker --website --author-name --version-name
                set skip 1
                continue
            case '-*'
                continue
        end
        echo $tok
    end
end

function __fdroid_repo_client_pos_count
    set -l pos (__fdroid_repo_client_positionals)
    echo (count $pos)
end

function __fdroid_repo_client_command
    set -l pos (__fdroid_repo_client_positionals)
    if test (count $pos) -ge 1
        echo $pos[1]
    end
end

function __fdroid_repo_client_subcommand
    set -l pos (__fdroid_repo_client_positionals)
    if test (count $pos) -ge 2
        echo $pos[2]
    end
end

function __fdroid_repo_client_use_subcommand
    test (__fdroid_repo_client_pos_count) -eq 0
end

function __fdroid_repo_client_subcommand_slot
    test (__fdroid_repo_client_pos_count) -eq 1
end

function __fdroid_repo_client_is
    set -l cmd (__fdroid_repo_client_command)
    for name in $argv
        if test "$cmd" = "$name"
            return 0
        end
    end
    return 1
end

function __fdroid_repo_client_is_meta
    set -l cmd (__fdroid_repo_client_command)
    set -l sub (__fdroid_repo_client_subcommand)
    test "$cmd" = metadata; and test "$sub" = $argv[1]
end

# Global options
complete -c fdroid-repo-client -s s -l server -r -f -d 'Server address'
complete -c fdroid-repo-client -s c -l config -r -F -d 'Client config file'
complete -c fdroid-repo-client -l lang -r -f -a 'zh-CN en-US auto' -d 'Output language'
complete -c fdroid-repo-client -l json -d 'Print a single JSON document'
complete -c fdroid-repo-client -l no-notify -d 'Disable desktop notifications'
complete -c fdroid-repo-client -s q -l quiet -d 'Suppress progress and job logs'
complete -c fdroid-repo-client -l non-interactive -d 'Script mode without prompts'
complete -c fdroid-repo-client -l script -d 'Script mode without prompts'
complete -c fdroid-repo-client -l show-unchanged -d 'Show unchanged entries in preview trees'
complete -c fdroid-repo-client -s V -l version -d 'Show client version'
complete -c fdroid-repo-client -s h -l help -d 'Show help'

# Commands
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a info -d 'Show server version, API version and limits'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a repos -d 'List configured repositories'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a apps -d 'List scanned apps'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a app -d 'Show app details'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a upload -d 'Upload APKs and wait for scanning'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a uploads -d 'List uploads'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a upload-show -d 'Show upload details'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a preview -d 'Create or show a preview'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a publish -d 'Upload, preview, confirm and publish'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a job -d 'Show a job'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a metadata -d 'Show, edit or upload metadata'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a menu -d 'Open the interactive menu'
complete -c fdroid-repo-client -n '__fdroid_repo_client_use_subcommand' -a help -d 'Show command help'

complete -c fdroid-repo-client -n '__fdroid_repo_client_is help; and __fdroid_repo_client_subcommand_slot' -a 'info repos apps app upload uploads upload-show preview publish job metadata menu help'

# preview show
complete -c fdroid-repo-client -n '__fdroid_repo_client_is preview; and __fdroid_repo_client_subcommand_slot' -a show -d 'Show an existing preview'

# metadata subcommands
complete -c fdroid-repo-client -n '__fdroid_repo_client_is metadata; and __fdroid_repo_client_subcommand_slot' -a show -d 'Show metadata'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is metadata; and __fdroid_repo_client_subcommand_slot' -a edit -d 'Edit metadata fields'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is metadata; and __fdroid_repo_client_subcommand_slot' -a upload -d 'Upload a metadata YAML file'

# Command options
complete -c fdroid-repo-client -n '__fdroid_repo_client_is preview publish' -l app -r -f -d 'App id'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is preview publish' -l appids -r -f -d 'Comma-separated app ids'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is preview publish' -l version-code -r -f -d 'Version code'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is publish' -l upload -r -f -d 'Existing upload id'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is publish' -l preview -r -f -d 'Existing preview id'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is publish' -l yes -d 'Skip final publish confirmation'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is publish' -l ack -d 'Acknowledge warnings'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is publish' -l dry-run -d 'Stop after preview'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is publish' -l typed -r -f -d 'Confirm replacement text'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is job' -l follow -d 'Poll until the job finishes'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l name -r -f -d 'Name'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l summary -r -f -d 'Summary'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l description -r -f -d 'Description'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l license -r -f -d 'License'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l categories -r -f -d 'Categories'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l source-code -r -f -d 'Source code URL'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l issue-tracker -r -f -d 'Issue tracker URL'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l website -r -f -d 'Website URL'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l author-name -r -f -d 'Author name'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l version-code -r -f -d 'CurrentVersionCode'
complete -c fdroid-repo-client -n '__fdroid_repo_client_is_meta edit' -l version-name -r -f -d 'CurrentVersionName'

# Files for upload and publish
complete -c fdroid-repo-client -n '__fdroid_repo_client_is upload publish' -F
