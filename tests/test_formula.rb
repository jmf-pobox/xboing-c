# frozen_string_literal: true

# Run through `make formula-coverage` so Homebrew supplies its real Formula DSL.
require "coverage"
require "fileutils"

path = "packaging/homebrew/xboing.rb"
Coverage.start
load path
lines = Coverage.result.fetch(path)

dependencies = Xboing.head.deps.reject(&:build?).map(&:name)
abort "Expected a direct dependency on sdl2-compat" unless dependencies.include?("sdl2-compat")
abort "Use the canonical SDL2 dependency name" if dependencies.include?("sdl2")

# Report only executable formula lines. The separate install jobs exercise
# the build itself; loading a formula does not execute its install method.
FileUtils.mkdir_p("build-coverage")
File.open("build-coverage/sonar-formula.xml", "w") do |report|
  report.puts %(<coverage version="1"><file path="#{path}">)
  lines.each_with_index do |hits, index|
    next if hits.nil?

    report.puts %(<lineToCover lineNumber="#{index + 1}" covered="#{hits.positive?}"/>)
  end
  report.puts "</file></coverage>"
end
